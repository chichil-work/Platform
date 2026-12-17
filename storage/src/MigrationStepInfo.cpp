#include "MigrationStepInfo.hpp"

#include "Hash.hpp"
#include "Overloaded.hpp"
#include <platform/storage/StorageError.hpp>

#include <cstddef>
#include <variant>

namespace platform::storage::detail {

namespace {

// Формат описаний входит в контрольные суммы, которые уже лежат в базах: менять его нельзя.
// Можно только добавлять новое, не меняя описания прежних операций.

std::string describe(TableKind kind) {
    switch (kind) {
    case TableKind::Plain:
        return "table";
    case TableKind::Record:
        return "record";
    case TableKind::TablePart:
        return "part";
    }
    throw StorageError("Неизвестный вид таблицы");
}

std::string describe(const ColumnType& type) {
    switch (type.kind) {
    case ColumnKind::Boolean:
        return "boolean";
    case ColumnKind::Integer:
        return "integer";
    case ColumnKind::Decimal:
        return "decimal(" + std::to_string(type.precision) + "," + std::to_string(type.scale) + ")";
    case ColumnKind::String:
        return "string(" + std::to_string(type.maxLength) + ")";
    case ColumnKind::Text:
        return "text";
    case ColumnKind::Date:
        return "date";
    case ColumnKind::DateTime:
        return "datetime";
    case ColumnKind::Uuid:
        return "uuid";
    case ColumnKind::Other:
        break;
    }
    throw StorageError("Неизвестный тип колонки");
}

std::string describe(const ColumnDefinition& column) {
    std::string text = column.name + " " + describe(column.type);
    if (column.notNull) {
        text += " not_null";
    }
    if (column.primaryKey) {
        text += " primary_key";
    }
    if (column.indexed) {
        text += " indexed";
    }
    if (column.reference) {
        text += " references " + column.reference->table;
        if (column.reference->cascade) {
            text += " cascade";
        }
    }
    return text;
}

std::string describe(const MigrationOperation& operation, DatabaseEngine engine) {
    return std::visit(
        Overloaded{
            [](const CreateTables& create) {
                std::string text = "create_tables";
                for (const TableDefinition& table : create.tables) {
                    text += "\n  " + describe(table.kind) + " " + table.name;
                    for (const ColumnDefinition& column : table.columns) {
                        text += "\n    " + describe(column);
                    }
                }
                return text;
            },
            [](const DropTable& drop) { return "drop_table " + drop.table; },
            [](const AddColumn& add) {
                return "add_column " + add.table + " " + describe(add.column);
            },
            [](const RenameColumn& rename) {
                return "rename_column " + rename.table + " " + rename.column + " " + rename.newName;
            },
            [](const ChangeColumnType& change) {
                return "change_type " + change.table + " " + change.column + " " +
                       describe(change.from) + " " + describe(change.to);
            },
            [](const DropColumn& drop) { return "drop_column " + drop.table + " " + drop.column; },
            [engine](const ExecuteSql& execute) {
                const std::string* sql = findSql(execute, engine);
                return "execute_sql " + (sql != nullptr ? *sql : std::string());
            },
        },
        operation);
}

} // namespace

std::string stepId(const std::string& module, int number) {
    constexpr std::size_t kDigits = 4;
    std::string digits = std::to_string(number);
    if (digits.size() < kDigits) {
        digits.insert(0, kDigits - digits.size(), '0');
    }
    return module + "/" + digits;
}

std::string stepChecksum(const MigrationStep& step, DatabaseEngine engine) {
    std::string text;
    for (const MigrationOperation& operation : step.operations) {
        text += describe(operation, engine) + "\n";
    }
    return hashOf(text);
}

const std::string* findSql(const ExecuteSql& operation, DatabaseEngine engine) noexcept {
    for (const EngineSql& variant : operation.variants) {
        if (variant.engine == engine) {
            return &variant.sql;
        }
    }
    return nullptr;
}

} // namespace platform::storage::detail
