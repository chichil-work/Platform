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

// Сверяет таблицы базы с ожидаемыми. Порядок колонок не важен.
// Лишними считаются только таблицы с префиксом одного из modules, кроме служебных: остальные создал
// кто-то другой.
std::vector<TableDifference> compareTables(const std::vector<TableDefinition>& expected,
                                           const std::vector<std::string>& modules,
                                           const std::vector<TableDefinition>& actual);
// То же для таблиц, описанных схемой (describeTables).
std::vector<TableDifference> compareTables(const kernel::Schema& schema,
                                           const std::vector<TableDefinition>& actual);

// Для сообщения администратору: "нет колонки trade_product.weight".
std::string describeDifference(const TableDifference& difference);

} // namespace platform::storage
