#include "ValueText.hpp"
#include <platform/kernel/ValueText.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/storage/TableRows.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace platform::storage {

namespace {

// Больше строк в одном INSERT не нужно: выигрыш дальше почти не растёт.
constexpr std::size_t kMaxRowsPerInsert = 1000;

std::vector<std::string> columnNames(const TableDefinition& table) {
    std::vector<std::string> names;
    for (const ColumnDefinition& column : table.columns) {
        names.push_back(column.name);
    }
    return names;
}

std::vector<std::string> primaryKey(const TableDefinition& table) {
    std::vector<std::string> names;
    for (const ColumnDefinition& column : table.columns) {
        if (column.primaryKey) {
            names.push_back(column.name);
        }
    }
    return names;
}

} // namespace

std::optional<std::string> valueToText(const kernel::Value& value) {
    return kernel::valueText(value);
}

kernel::Value valueFromText(const std::optional<std::string>& text, ColumnKind kind) {
    return detail::parseValueText(text, kind);
}

void requireKnownColumns(const TableDefinition& table) {
    for (const ColumnDefinition& column : table.columns) {
        if (column.type.kind == ColumnKind::Other) {
            throw StorageError("Колонка " + table.name + "." + column.name +
                               " типа, которого нет в платформе: таблицу не перенести");
        }
    }
}

void readTableRows(Transaction& transaction, const SqlDialect& dialect,
                   const TableDefinition& table, std::size_t batchSize,
                   const std::function<void(const std::vector<ValueRow>&)>& consume) {
    requireKnownColumns(table);
    const std::vector<std::string> columns = columnNames(table);
    std::vector<std::string> order = primaryKey(table);
    if (order.empty()) {
        // Без ключа порядок строк задают все колонки: копия одной базы всегда одинакова.
        order = columns;
    }
    const std::string sql = dialect.selectRows(table.name, columns, order);
    transaction.queryInBatches(sql, batchSize, [&](const std::vector<Transaction::Row>& rows) {
        std::vector<ValueRow> values;
        values.reserve(rows.size());
        for (const Transaction::Row& row : rows) {
            ValueRow& converted = values.emplace_back();
            converted.reserve(row.size());
            for (std::size_t i = 0; i < row.size(); ++i) {
                converted.push_back(dialect.fromText(row[i], table.columns.at(i).type.kind));
            }
        }
        consume(values);
    });
}

void insertTableRows(Transaction& transaction, const SqlDialect& dialect,
                     const TableDefinition& table, const std::vector<ValueRow>& rows) {
    requireKnownColumns(table);
    const std::vector<std::string> columns = columnNames(table);
    if (rows.empty() || columns.empty()) {
        return;
    }
    const std::size_t byParameters = dialect.maxParameters() / columns.size();
    const std::size_t perInsert = std::clamp<std::size_t>(byParameters, 1, kMaxRowsPerInsert);
    for (std::size_t first = 0; first < rows.size(); first += perInsert) {
        const std::size_t count = std::min(perInsert, rows.size() - first);
        Transaction::Row parameters;
        parameters.reserve(count * columns.size());
        for (std::size_t i = first; i < first + count; ++i) {
            if (rows[i].size() != columns.size()) {
                throw StorageError("Строка для " + table.name + ": значений " +
                                   std::to_string(rows[i].size()) + ", а колонок " +
                                   std::to_string(columns.size()));
            }
            for (const kernel::Value& value : rows[i]) {
                parameters.push_back(dialect.toText(value));
            }
        }
        transaction.query(dialect.insertRows(table.name, columns, count), parameters);
    }
}

} // namespace platform::storage
