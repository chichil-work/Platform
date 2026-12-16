#include "FieldTypeText.hpp"
#include "ValidateMigrations.hpp"
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/DraftMigrations.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <variant>

namespace platform::storage {

namespace {

// Отступ операций внутри шага.
const std::string kIndent = "     ";

std::string inQuotes(const std::string& text) {
    return "\"" + text + "\"";
}

// Колонка поля Record, а не служебная.
bool isField(const ColumnDefinition& column) {
    return !column.notNull && !column.primaryKey && column.type.kind != ColumnKind::Other &&
           (column.type.kind != ColumnKind::Uuid || column.reference.has_value());
}

// {"weight", FieldType::decimal(10, 3)}
std::string fieldCode(const ColumnDefinition& column) {
    return "{" + inQuotes(column.name) + ", FieldType::" + detail::fieldTypeText(column) + "}";
}

std::string addColumnCode(const std::string& table, const ColumnDefinition& column) {
    return "AddColumn{" + inQuotes(table) + ", fieldColumn(" + fieldCode(column) + ")},";
}

std::string dropColumnCode(const std::string& table, const ColumnDefinition& column) {
    return "DropColumn{" + inQuotes(table) + ", " + inQuotes(column.name) + "},";
}

// recordTable("trade_unit", FieldSet({...})) или tablePartTable("trade_receipt", "lines", ...)
std::string tableCode(const TableDefinition& table, const std::string& indent) {
    const std::size_t separator = table.name.find("__");
    std::string code = separator == std::string::npos
                           ? "recordTable(" + inQuotes(table.name)
                           : "tablePartTable(" + inQuotes(table.name.substr(0, separator)) + ", " +
                                 inQuotes(table.name.substr(separator + 2));
    std::string fields;
    for (const ColumnDefinition& column : table.columns) {
        if (isField(column)) {
            fields += indent + "    " + fieldCode(column) + ",\n";
        }
    }
    code += fields.empty() ? ", FieldSet())" : ", FieldSet({\n" + fields + indent + "}))";
    return code;
}

std::string columnTypeCode(const ColumnType& type) {
    switch (type.kind) {
    case ColumnKind::String:
        return "{ColumnKind::String, 0, 0, " + std::to_string(type.maxLength) + "}";
    case ColumnKind::Decimal:
        return "{ColumnKind::Decimal, " + std::to_string(type.precision) + ", " +
               std::to_string(type.scale) + "}";
    case ColumnKind::Integer:
        return "{ColumnKind::Integer}";
    default:
        // Остальные типы без потери данных ни во что, кроме текста, не превращаются.
        return "{ColumnKind::Text}";
    }
}

std::string changeColumnCode(const ChangedColumn& changed) {
    const std::string place = changed.table + "." + changed.expected.name;
    ColumnDefinition retyped = changed.actual;
    retyped.type = changed.expected.type;
    if (retyped == changed.expected &&
        detail::keepsAllValues(changed.actual.type, changed.expected.type)) {
        return kIndent + "ChangeColumnType{" + inQuotes(changed.table) + ", " +
               inQuotes(changed.expected.name) + ", " + columnTypeCode(changed.actual.type) + ", " +
               columnTypeCode(changed.expected.type) + "},\n";
    }
    if (changed.actual.type == changed.expected.type) {
        return kIndent + "// " + describeDifference(changed) + ".\n" + kIndent +
               "// Готовой операции для этого нет, нужен ExecuteSql.\n";
    }
    return kIndent + "// " + place + ": " + detail::fieldTypeText(changed.actual) + " -> " +
           detail::fieldTypeText(changed.expected) + ".\n" + kIndent +
           "// Готовой операции для этого нет. Нужна новая колонка и перенос данных через "
           "ExecuteSql.\n";
}

std::string missingColumnCode(const MissingColumn& missing) {
    if (!isField(missing.column)) {
        return kIndent + "// " + missing.table + "." + missing.column.name +
               " - служебная колонка, её удалил один из шагов. Исправьте этот шаг.\n";
    }
    return kIndent + addColumnCode(missing.table, missing.column) + "\n";
}

std::string extraColumnCode(const ExtraColumn& extra) {
    return kIndent + dropColumnCode(extra.table, extra.column) + " // удалит данные колонки\n";
}

// Обе операции закомментированы намеренно: выбирает разработчик.
std::string renameChoiceCode(const ExtraColumn& old, const ColumnDefinition& column) {
    return kIndent + "// Нет " + column.name + ", но есть лишняя " + old.column.name +
           " того же типа. Оставьте одно из двух.\n" + kIndent +
           "// Поле переименовано, данные сохранятся:\n" + kIndent + "// RenameColumn{" +
           inQuotes(old.table) + ", " + inQuotes(old.column.name) + ", " + inQuotes(column.name) +
           "},\n" + kIndent + "// Это разные поля, данные " + old.column.name +
           " будут удалены:\n" + kIndent + "// " + addColumnCode(old.table, column) + "\n" +
           kIndent + "// " + dropColumnCode(old.table, old.column) + "\n";
}

// Модуль, который должен исправить различие: владелец колонки, части или Record.
std::string findOwner(const kernel::Schema& schema, const std::string& table,
                      const std::string& column) {
    const std::size_t separator = table.find("__");
    const std::string part =
        separator == std::string::npos ? std::string() : table.substr(separator + 2);
    std::string owner;
    for (const std::string& name : {table, part, column}) {
        for (const kernel::ModuleDescriptor& module : schema.modules()) {
            if (kernel::hasModulePrefix(name, module.name)) {
                owner = module.name;
            }
        }
    }
    return owner;
}

// Различия одного модуля, разложенные по видам.
struct ModuleDifferences {
    std::vector<MissingTable> missingTables;
    std::vector<ExtraTable> extraTables;
    std::vector<MissingColumn> missingColumns;
    std::vector<ExtraColumn> extraColumns;
    std::vector<ChangedColumn> changedColumns;
};

// Таблицу создаёт её модуль, а поля, которыми её расширили другие, добавляют они сами.
template <typename Owns>
void addMissingTable(const TableDefinition& table, const Owns& owns, ModuleDifferences& selected) {
    const bool ownTable = owns(table.name, "");
    TableDefinition ownPart{table.name};
    for (const ColumnDefinition& column : table.columns) {
        if (!owns(table.name, column.name)) {
            continue;
        }
        if (ownTable) {
            ownPart.columns.push_back(column);
        } else {
            selected.missingColumns.push_back({table.name, column});
        }
    }
    if (ownTable) {
        selected.missingTables.push_back({std::move(ownPart)});
    }
}

ModuleDifferences selectForModule(const std::vector<TableDifference>& differences,
                                  const kernel::Schema& schema, const std::string& module) {
    const auto owns = [&](const std::string& table, const std::string& column) {
        return findOwner(schema, table, column) == module;
    };
    ModuleDifferences selected;
    for (const TableDifference& difference : differences) {
        if (const auto* missingTable = std::get_if<MissingTable>(&difference)) {
            addMissingTable(missingTable->table, owns, selected);
        } else if (const auto* extraTable = std::get_if<ExtraTable>(&difference)) {
            if (owns(extraTable->table, "")) {
                selected.extraTables.push_back(*extraTable);
            }
        } else if (const auto* missing = std::get_if<MissingColumn>(&difference)) {
            if (owns(missing->table, missing->column.name)) {
                selected.missingColumns.push_back(*missing);
            }
        } else if (const auto* extra = std::get_if<ExtraColumn>(&difference)) {
            if (owns(extra->table, extra->column.name)) {
                selected.extraColumns.push_back(*extra);
            }
        } else if (const auto* changed = std::get_if<ChangedColumn>(&difference)) {
            if (owns(changed->table, changed->expected.name)) {
                selected.changedColumns.push_back(*changed);
            }
        }
    }
    return selected;
}

std::string draftOperations(ModuleDifferences differences) {
    std::string code;
    if (!differences.missingTables.empty()) {
        const std::string indent = kIndent + "    ";
        code += kIndent + "CreateTables{{\n";
        for (const MissingTable& missing : differences.missingTables) {
            code += indent + tableCode(missing.table, indent) + ",\n";
        }
        code += kIndent + "}},\n";
    }
    for (const MissingColumn& missing : differences.missingColumns) {
        auto& extras = differences.extraColumns;
        const auto renamed =
            std::find_if(extras.begin(), extras.end(), [&missing](const ExtraColumn& extra) {
                return extra.table == missing.table && extra.column.type == missing.column.type &&
                       extra.column.reference == missing.column.reference &&
                       isField(extra.column) && isField(missing.column);
            });
        if (renamed == extras.end()) {
            code += missingColumnCode(missing);
        } else {
            code += renameChoiceCode(*renamed, missing.column);
            extras.erase(renamed);
        }
    }
    for (const ChangedColumn& changed : differences.changedColumns) {
        code += changeColumnCode(changed);
    }
    for (const ExtraColumn& extra : differences.extraColumns) {
        code += extraColumnCode(extra);
    }
    // С конца: таблица части идёт после таблицы своей записи и ссылается на неё.
    for (auto extra = differences.extraTables.rbegin(); extra != differences.extraTables.rend();
         ++extra) {
        code += kIndent + "DropTable{" + inQuotes(extra->table) +
                "}, // удалит таблицу вместе с данными\n";
    }
    return code;
}

std::size_t countSteps(const std::vector<ModuleMigrations>& migrations, const std::string& module) {
    const auto found =
        std::find_if(migrations.begin(), migrations.end(),
                     [&module](const ModuleMigrations& item) { return item.module == module; });
    return found != migrations.end() ? found->steps.size() : 0;
}

} // namespace

std::string draftMigrations(const std::vector<TableDifference>& differences,
                            const kernel::Schema& schema,
                            const std::vector<ModuleMigrations>& migrations) {
    std::string draft;
    for (const kernel::ModuleDescriptor& module : schema.modules()) {
        const std::string operations =
            draftOperations(selectForModule(differences, schema, module.name));
        if (operations.empty()) {
            continue;
        }
        draft += "// Модуль " + module.name +
                 ". Проверьте, назовите шаг и добавьте его в конец шагов модуля.\n{" +
                 std::to_string(countSteps(migrations, module.name) + 1) +
                 ",\n \"change_me\",\n {\n" + operations + " }},\n";
    }
    return draft;
}

} // namespace platform::storage
