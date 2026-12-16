#include "PostgresDialect.hpp"

#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/StorageError.hpp>

#include <cstdint>
#include <string_view>

namespace platform::storage::postgres {

namespace {

std::string quoteName(std::string_view name) {
    std::string result = "\"";
    for (const char symbol : name) {
        if (symbol == '"') {
            result += '"';
        }
        result += symbol;
    }
    result += '"';
    return result;
}

std::string typeName(const ColumnType& type) {
    switch (type.kind) {
    case ColumnKind::Boolean:
        return "BOOLEAN";
    case ColumnKind::Integer:
        return "BIGINT";
    case ColumnKind::Decimal:
        return "NUMERIC(" + std::to_string(type.precision) + ", " + std::to_string(type.scale) +
               ")";
    case ColumnKind::String:
        return "VARCHAR(" + std::to_string(type.maxLength) + ")";
    case ColumnKind::Text:
        return "TEXT";
    case ColumnKind::Date:
        return "DATE";
    case ColumnKind::DateTime:
        return "TIMESTAMPTZ";
    case ColumnKind::Uuid:
        return "UUID";
    }
    throw StorageError("Неизвестный тип колонки");
}

// 16 шестнадцатеричных цифр FNV-1a. Результат не должен меняться между версиями платформы.
std::string hashOf(std::string_view text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char symbol : text) {
        hash ^= static_cast<unsigned char>(symbol);
        hash *= 1099511628211ULL;
    }
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string result;
    for (int shift = 60; shift >= 0; shift -= 4) {
        result += kDigits[(hash >> static_cast<unsigned>(shift)) & 0xFU];
    }
    return result;
}

// Имя индекса или ограничения. Длинное PostgreSQL молча обрезал бы, и имена могли бы совпасть,
// поэтому конец заменяется хешем.
std::string objectName(std::string_view prefix, const TableDefinition& table,
                       const ColumnDefinition& column) {
    const std::string name = std::string(prefix) + "_" + table.name + "__" + column.name;
    if (name.size() <= kernel::kMaxNameLength) {
        return name;
    }
    const std::string hash = hashOf(name);
    return name.substr(0, kernel::kMaxNameLength - hash.size() - 1) + "_" + hash;
}

std::string createTable(const TableDefinition& table) {
    std::string sql = "CREATE TABLE " + quoteName(table.name) + " (";
    const char* separator = "\n    ";
    for (const ColumnDefinition& column : table.columns) {
        sql += separator + quoteName(column.name) + " " + typeName(column.type);
        if (column.notNull) {
            sql += " NOT NULL";
        }
        if (column.primaryKey) {
            sql += " PRIMARY KEY";
        }
        separator = ",\n    ";
    }
    return sql + "\n)";
}

std::string createIndex(const TableDefinition& table, const ColumnDefinition& column) {
    return "CREATE INDEX " + quoteName(objectName("ix", table, column)) + " ON " +
           quoteName(table.name) + " (" + quoteName(column.name) + ")";
}

// Проверка откладывается до конца транзакции: связанные записи можно сохранять в любом порядке.
std::string addForeignKey(const TableDefinition& table, const ColumnDefinition& column) {
    return "ALTER TABLE " + quoteName(table.name) + " ADD CONSTRAINT " +
           quoteName(objectName("fk", table, column)) + " FOREIGN KEY (" + quoteName(column.name) +
           ") REFERENCES " + quoteName(column.reference->table) + " (\"id\")" +
           (column.reference->cascade ? " ON DELETE CASCADE" : "") +
           " DEFERRABLE INITIALLY DEFERRED";
}

} // namespace

std::vector<std::string>
PostgresDialect::createTables(const std::vector<TableDefinition>& tables) const {
    std::vector<std::string> statements;
    for (const TableDefinition& table : tables) {
        statements.push_back(createTable(table));
        for (const ColumnDefinition& column : table.columns) {
            if (column.indexed) {
                statements.push_back(createIndex(table, column));
            }
        }
    }
    // Внешние ключи - когда есть все таблицы.
    for (const TableDefinition& table : tables) {
        for (const ColumnDefinition& column : table.columns) {
            if (column.reference) {
                statements.push_back(addForeignKey(table, column));
            }
        }
    }
    return statements;
}

} // namespace platform::storage::postgres
