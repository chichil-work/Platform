#include "PostgresDialect.hpp"

#include "../Hash.hpp"
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/StorageError.hpp>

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
    case ColumnKind::Other:
        break;
    }
    throw StorageError("Неизвестный тип колонки");
}

// Имя индекса или ограничения. Длинное PostgreSQL молча обрезал бы, и имена могли бы совпасть,
// поэтому конец заменяется хешем.
std::string objectName(std::string_view prefix, const std::string& table,
                       const std::string& column) {
    const std::string name = std::string(prefix) + "_" + table + "__" + column;
    if (name.size() <= kernel::kMaxNameLength) {
        return name;
    }
    const std::string hash = detail::hashOf(name);
    return name.substr(0, kernel::kMaxNameLength - hash.size() - 1) + "_" + hash;
}

std::string columnSql(const ColumnDefinition& column) {
    return quoteName(column.name) + " " + typeName(column.type) +
           (column.notNull ? " NOT NULL" : "") + (column.primaryKey ? " PRIMARY KEY" : "");
}

std::string createTable(const TableDefinition& table) {
    std::string sql = "CREATE TABLE " + quoteName(table.name) + " (";
    const char* separator = "\n    ";
    for (const ColumnDefinition& column : table.columns) {
        sql += separator + columnSql(column);
        separator = ",\n    ";
    }
    return sql + "\n)";
}

std::string createIndex(const std::string& table, const ColumnDefinition& column) {
    return "CREATE INDEX " + quoteName(objectName("ix", table, column.name)) + " ON " +
           quoteName(table) + " (" + quoteName(column.name) + ")";
}

// Проверка откладывается до конца транзакции: связанные записи можно сохранять в любом порядке.
std::string addForeignKey(const std::string& table, const ColumnDefinition& column) {
    return "ALTER TABLE " + quoteName(table) + " ADD CONSTRAINT " +
           quoteName(objectName("fk", table, column.name)) + " FOREIGN KEY (" +
           quoteName(column.name) + ") REFERENCES " + quoteName(column.reference->table) +
           " (\"id\")" + (column.reference->cascade ? " ON DELETE CASCADE" : "") +
           " DEFERRABLE INITIALLY DEFERRED";
}

} // namespace

DatabaseEngine PostgresDialect::engine() const noexcept {
    return DatabaseEngine::PostgreSql;
}

std::vector<std::string>
PostgresDialect::createTables(const std::vector<TableDefinition>& tables) const {
    std::vector<std::string> statements;
    for (const TableDefinition& table : tables) {
        statements.push_back(createTable(table));
        for (const ColumnDefinition& column : table.columns) {
            if (column.indexed) {
                statements.push_back(createIndex(table.name, column));
            }
        }
    }
    // Внешние ключи - когда есть все таблицы.
    for (const TableDefinition& table : tables) {
        for (const ColumnDefinition& column : table.columns) {
            if (column.reference) {
                statements.push_back(addForeignKey(table.name, column));
            }
        }
    }
    return statements;
}

std::vector<std::string> PostgresDialect::dropTable(const std::string& table) const {
    return {"DROP TABLE " + quoteName(table)};
}

std::vector<std::string> PostgresDialect::addColumn(const std::string& table,
                                                    const ColumnDefinition& column) const {
    std::vector<std::string> statements = {"ALTER TABLE " + quoteName(table) + " ADD COLUMN " +
                                           columnSql(column)};
    if (column.indexed) {
        statements.push_back(createIndex(table, column));
    }
    if (column.reference) {
        statements.push_back(addForeignKey(table, column));
    }
    return statements;
}

std::vector<std::string> PostgresDialect::renameColumn(const std::string& table,
                                                       const std::string& column,
                                                       const std::string& newName) const {
    const std::string index = objectName("ix", table, column);
    const std::string key = objectName("fk", table, column);
    // Со старыми именами нельзя было бы снова завести колонку с прежним названием.
    // Есть ли у колонки индекс и внешний ключ, отсюда не видно, поэтому проверяет сама СУБД.
    return {
        "ALTER TABLE " + quoteName(table) + " RENAME COLUMN " + quoteName(column) + " TO " +
            quoteName(newName),
        "DO $$ BEGIN\n"
        "IF to_regclass('" +
            quoteName(index) + "') IS NOT NULL THEN\n    ALTER INDEX " + quoteName(index) +
            " RENAME TO " + quoteName(objectName("ix", table, newName)) +
            ";\nEND IF;\n"
            "IF EXISTS (SELECT 1 FROM pg_constraint WHERE conrelid = to_regclass('" +
            quoteName(table) + "') AND conname = '" + key + "') THEN\n    ALTER TABLE " +
            quoteName(table) + " RENAME CONSTRAINT " + quoteName(key) + " TO " +
            quoteName(objectName("fk", table, newName)) + ";\nEND IF;\nEND $$",
    };
}

std::vector<std::string> PostgresDialect::changeColumnType(const std::string& table,
                                                           const std::string& column,
                                                           const ColumnType& type) const {
    return {"ALTER TABLE " + quoteName(table) + " ALTER COLUMN " + quoteName(column) + " TYPE " +
            typeName(type)};
}

// Индекс и внешний ключ колонки PostgreSQL удаляет сам.
std::vector<std::string> PostgresDialect::dropColumn(const std::string& table,
                                                     const std::string& column) const {
    return {"ALTER TABLE " + quoteName(table) + " DROP COLUMN " + quoteName(column)};
}

} // namespace platform::storage::postgres
