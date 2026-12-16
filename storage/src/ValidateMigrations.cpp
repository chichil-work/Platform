#include "ValidateMigrations.hpp"

#include "MigrationStepInfo.hpp"
#include "Overloaded.hpp"
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/StorageError.hpp>

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <variant>

namespace platform::storage::detail {

namespace {

std::string inQuotes(const std::string& name) {
    return "\"" + name + "\"";
}

// Имя таблицы: "trade_receipt" или "trade_receipt__lines".
struct TableName {
    std::string_view record;
    std::string_view part;
};

TableName parseTableName(const std::string& name) {
    const std::size_t separator = name.find("__");
    const std::string_view view = name;
    const bool hasPart = separator != std::string::npos;
    const TableName table{view.substr(0, separator),
                          hasPart ? view.substr(separator + 2) : std::string_view()};
    if (name.size() > kernel::kMaxNameLength || !kernel::isValidName(table.record) ||
        (hasPart && !kernel::isValidName(table.part))) {
        throw StorageError("неверное имя таблицы " + inQuotes(name));
    }
    return table;
}

// Своя таблица: Record модуля или часть, которую модуль добавил в чужой Record.
bool ownsTable(const std::string& module, const std::string& name) {
    const TableName table = parseTableName(name);
    return kernel::hasModulePrefix(table.record, module) ||
           kernel::hasModulePrefix(table.part, module);
}

void requireOwnTable(const std::string& module, const std::string& table) {
    if (!ownsTable(module, table)) {
        throw StorageError("таблица " + inQuotes(table) + " принадлежит другому модулю");
    }
}

void requireOwnColumn(const std::string& module, const std::string& table,
                      const std::string& column) {
    if (!kernel::isValidName(column)) {
        throw StorageError("неверное имя колонки " + inQuotes(table + "." + column));
    }
    if (!ownsTable(module, table) && !kernel::hasModulePrefix(column, module)) {
        throw StorageError("колонка " + inQuotes(table + "." + column) +
                           " принадлежит другому модулю");
    }
}

void validateOperation(const std::string& module, const MigrationOperation& operation,
                       DatabaseEngine engine) {
    std::visit(Overloaded{
                   [&module](const CreateTables& create) {
                       for (const TableDefinition& table : create.tables) {
                           requireOwnTable(module, table.name);
                           for (const ColumnDefinition& column : table.columns) {
                               requireOwnColumn(module, table.name, column.name);
                           }
                       }
                   },
                   [&module](const DropTable& drop) { requireOwnTable(module, drop.table); },
                   [&module](const AddColumn& add) {
                       requireOwnColumn(module, add.table, add.column.name);
                   },
                   [&module](const RenameColumn& rename) {
                       requireOwnColumn(module, rename.table, rename.column);
                       requireOwnColumn(module, rename.table, rename.newName);
                   },
                   [&module](const ChangeColumnType& change) {
                       requireOwnColumn(module, change.table, change.column);
                       if (!keepsAllValues(change.from, change.to)) {
                           throw StorageError("смена типа " +
                                              inQuotes(change.table + "." + change.column) +
                                              " может потерять данные");
                       }
                   },
                   [&module](const DropColumn& drop) {
                       requireOwnColumn(module, drop.table, drop.column);
                   },
                   [engine](const ExecuteSql& execute) {
                       const std::string* sql = findSql(execute, engine);
                       if (sql == nullptr || sql->empty()) {
                           throw StorageError("нет SQL для СУБД этой базы");
                       }
                   },
               },
               operation);
}

// stepCounts - сколько шагов у модулей, которые идут раньше.
void validateStep(const std::string& module, const MigrationStep& step, int expectedNumber,
                  const std::map<std::string, int>& stepCounts, DatabaseEngine engine) {
    if (step.number != expectedNumber) {
        throw StorageError("ожидался номер " + std::to_string(expectedNumber));
    }
    if (!kernel::isValidName(step.name)) {
        throw StorageError("неверное имя шага " + inQuotes(step.name));
    }
    if (step.operations.empty()) {
        throw StorageError("в шаге нет операций");
    }
    for (const StepReference& reference : step.after) {
        const auto found = stepCounts.find(reference.module);
        if (found == stepCounts.end() || reference.number < 1 || reference.number > found->second) {
            throw StorageError("нужен шаг " + stepId(reference.module, reference.number) +
                               ", но его нет");
        }
    }
    for (const MigrationOperation& operation : step.operations) {
        validateOperation(module, operation, engine);
    }
}

} // namespace

bool keepsAllValues(const ColumnType& from, const ColumnType& to) noexcept {
    if (from.kind == ColumnKind::String) {
        return to.kind == ColumnKind::Text ||
               (to.kind == ColumnKind::String && to.maxLength > from.maxLength);
    }
    // Если целое число не поместится, СУБД сообщит об ошибке, а не округлит.
    if (from.kind == ColumnKind::Integer) {
        return to.kind == ColumnKind::Decimal;
    }
    return from.kind == ColumnKind::Decimal && to.kind == ColumnKind::Decimal && from != to &&
           to.scale >= from.scale && to.precision - to.scale >= from.precision - from.scale;
}

void validateMigrations(const std::vector<ModuleMigrations>& modules, DatabaseEngine engine) {
    std::map<std::string, int> stepCounts;
    for (const ModuleMigrations& migrations : modules) {
        if (!kernel::isValidModuleName(migrations.module)) {
            throw StorageError("Неверное имя модуля " + inQuotes(migrations.module));
        }
        if (stepCounts.count(migrations.module) != 0) {
            throw StorageError("Модуль " + inQuotes(migrations.module) + " указан дважды");
        }
        int count = 0;
        for (const MigrationStep& step : migrations.steps) {
            ++count;
            try {
                validateStep(migrations.module, step, count, stepCounts, engine);
            } catch (const StorageError& error) {
                throw StorageError("Шаг " + stepId(migrations.module, step.number) + ": " +
                                   error.what());
            }
        }
        stepCounts[migrations.module] = count;
    }
}

} // namespace platform::storage::detail
