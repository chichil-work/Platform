#include "FieldTypeText.hpp"
#include "Overloaded.hpp"
#include <platform/kernel/RecordDescriptor.hpp>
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

bool belongsToModules(const std::string& table, const std::vector<std::string>& modules) {
    return !isServiceTable(table) &&
           std::any_of(modules.begin(), modules.end(), [&table](const std::string& module) {
               return kernel::hasModulePrefix(table, module);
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

} // namespace

std::vector<TableDifference> compareTables(const std::vector<TableDefinition>& expected,
                                           const std::vector<std::string>& modules,
                                           const std::vector<TableDefinition>& actual) {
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
        if (findByName(expected, table.name) == nullptr && belongsToModules(table.name, modules)) {
            differences.emplace_back(ExtraTable{table.name});
        }
    }
    return differences;
}

std::vector<TableDifference> compareTables(const kernel::Schema& schema,
                                           const std::vector<TableDefinition>& actual) {
    std::vector<std::string> modules;
    for (const kernel::ModuleDescriptor& module : schema.modules()) {
        modules.push_back(module.name);
    }
    return compareTables(describeTables(schema), modules, actual);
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
                       detail::describeColumn(changed.actual) + "; по описанию " +
                       detail::describeColumn(changed.expected);
            },
        },
        difference);
}

} // namespace platform::storage
