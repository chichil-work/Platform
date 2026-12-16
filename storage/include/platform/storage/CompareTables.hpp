#pragma once

#include <platform/kernel/Schema.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <string>
#include <variant>
#include <vector>

namespace platform::storage {

struct MissingTable {
    TableDefinition table;
};

// В базе есть, в описании Record нет.
struct ExtraTable {
    std::string table;
};

struct MissingColumn {
    std::string table;
    ColumnDefinition column;
};

struct ExtraColumn {
    std::string table;
    ColumnDefinition column;
};

struct ChangedColumn {
    std::string table;
    ColumnDefinition expected;
    ColumnDefinition actual;
};

using TableDifference =
    std::variant<MissingTable, ExtraTable, MissingColumn, ExtraColumn, ChangedColumn>;

// Сверяет таблицы базы с описанием Record. Порядок колонок не важен.
// Таблицы, имя которых не начинается с имени модуля схемы, не учитываются: их создал кто-то другой.
std::vector<TableDifference> compareTables(const kernel::Schema& schema,
                                           const std::vector<TableDefinition>& actual);

// Для сообщения администратору: "нет колонки trade_product.weight".
std::string describeDifference(const TableDifference& difference);

} // namespace platform::storage
