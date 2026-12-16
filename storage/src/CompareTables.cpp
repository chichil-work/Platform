#include "FieldTypeText.hpp"
#include "Overloaded.hpp"
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/ApplyMigrations.hpp>
#include <platform/storage/CompareTables.hpp>

#include <algorithm>

namespace platform::storage {

namespace {

// Таблица или колонка с таким именем, nullptr - если её нет.
template <typename Item>
const Item* findByName(const std::vector<Item>& items, const std::string& name) {
    const auto found = std::find_if(items.begin(), items.end(),
                                    [&name](const Item& item) { return item.name == name; });
    return found != items.end() ? &*found : nullptr;
}

bool belongsToModules(const std::string& table, const kernel::Schema& schema) {
    const auto& modules = schema.modules();
    return table != kMigrationJournalTable &&
           std::any_of(modules.begin(), modules.end(),
                       [&table](const kernel::ModuleDescriptor& module) {
                           return kernel::hasModulePrefix(table, module.name);
                       });
}

void compareColumns(const TableDefinition& expected, const TableDefinition& actual,
                    std::vector<TableDifference>& differences) {
    for (const ColumnDefinition& column : expected.columns) {
        const ColumnDefinition* existing = findByName(actual.columns, column.name);
        if (existing == nullptr) {
            differences.emplace_back(MissingColumn{expected.name, column});
        } else if (*existing != column) {
            differences.emplace_back(ChangedColumn{expected.name, column, *existing});
        }
    }
    for (const ColumnDefinition& column : actual.columns) {
        if (findByName(expected.columns, column.name) == nullptr) {
            differences.emplace_back(ExtraColumn{expected.name, column});
        }
    }
}

std::string describeColumn(const ColumnDefinition& column) {
    std::string text = detail::fieldTypeText(column);
    if (column.primaryKey) {
        text += ", первичный ключ";
    }
    if (column.notNull) {
        text += ", обязательная";
    }
    if (column.indexed) {
        text += ", с индексом";
    }
    if (column.reference && column.reference->cascade) {
        text += ", удаляется вместе с записью";
    }
    return text;
}

} // namespace

std::vector<TableDifference> compareTables(const kernel::Schema& schema,
                                           const std::vector<TableDefinition>& actual) {
    const std::vector<TableDefinition> expected = describeTables(schema);
    std::vector<TableDifference> differences;
    for (const TableDefinition& table : expected) {
        const TableDefinition* existing = findByName(actual, table.name);
        if (existing == nullptr) {
            differences.emplace_back(MissingTable{table});
        } else {
            compareColumns(table, *existing, differences);
        }
    }
    for (const TableDefinition& table : actual) {
        if (findByName(expected, table.name) == nullptr && belongsToModules(table.name, schema)) {
            differences.emplace_back(ExtraTable{table.name});
        }
    }
    return differences;
}

std::string describeDifference(const TableDifference& difference) {
    return std::visit(
        detail::Overloaded{
            [](const MissingTable& missing) { return "нет таблицы " + missing.table.name; },
            [](const ExtraTable& extra) { return "лишняя таблица " + extra.table; },
            [](const MissingColumn& missing) {
                return "нет колонки " + missing.table + "." + missing.column.name;
            },
            [](const ExtraColumn& extra) {
                return "лишняя колонка " + extra.table + "." + extra.column.name;
            },
            [](const ChangedColumn& changed) {
                return "колонка " + changed.table + "." + changed.expected.name + ": в базе " +
                       describeColumn(changed.actual) + "; по описанию " +
                       describeColumn(changed.expected);
            },
        },
        difference);
}

} // namespace platform::storage
