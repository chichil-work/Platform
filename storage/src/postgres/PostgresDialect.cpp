#include "PostgresDialect.hpp"

#include "../Hash.hpp"
#include "../Overloaded.hpp"
#include <platform/kernel/PlatformRole.hpp>
#include <platform/kernel/PlatformUser.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/Accounts.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

namespace platform::storage::postgres {

namespace {

std::string quotedName(std::string_view name) {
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
    return quotedName(column.name) + " " + typeName(column.type) +
           (column.notNull ? " NOT NULL" : "") + (column.primaryKey ? " PRIMARY KEY" : "");
}

std::string createTable(const TableDefinition& table) {
    std::string sql = "CREATE TABLE " + quotedName(table.name) + " (";
    const char* separator = "\n    ";
    for (const ColumnDefinition& column : table.columns) {
        sql += separator + columnSql(column);
        separator = ",\n    ";
    }
    return sql + "\n)";
}

std::vector<std::string> indexStatements(const std::string& table, const ColumnDefinition& column) {
    const auto create = [&](std::string_view prefix, const std::string& columns) {
        return "CREATE INDEX " + quotedName(objectName(prefix, table, column.name)) + " ON " +
               quotedName(table) + " (" + columns + ")";
    };
    std::vector<std::string> statements;
    if (column.indexed) {
        statements.push_back(create("ix", quotedName(column.name)));
    }
    if (column.sorted) {
        statements.push_back(create("sx", quotedName(column.name) + ", \"id\""));
    }
    return statements;
}

// Проверка откладывается до конца транзакции: связанные записи можно сохранять в любом порядке.
std::string foreignKeyStatement(const std::string& table, const ColumnDefinition& column) {
    return "ALTER TABLE " + quotedName(table) + " ADD CONSTRAINT " +
           quotedName(objectName("fk", table, column.name)) + " FOREIGN KEY (" +
           quotedName(column.name) + ") REFERENCES " + quotedName(column.reference->table) +
           " (\"id\")" + (column.reference->cascade ? " ON DELETE CASCADE" : "") +
           " DEFERRABLE INITIALLY DEFERRED";
}

// Строковая константа SQL.
std::string quoteText(std::string_view text) {
    std::string result = "'";
    for (const char symbol : text) {
        if (symbol == '\'') {
            result += '\'';
        }
        result += symbol;
    }
    result += '\'';
    return result;
}

struct ColumnPlace {
    std::string table;
    std::string column;
};

// Переименовывает индексы и внешний ключ колонки, если они есть. table - имя таблицы сейчас.
// Со старыми именами нельзя было бы снова завести колонку или таблицу с прежним названием.
// Есть ли у колонки индексы и внешний ключ, отсюда не всегда видно, поэтому проверяет сама СУБД.
std::string renameColumnObjects(const std::string& table, const ColumnPlace& from,
                                const ColumnPlace& to) {
    std::string sql = "DO $$ BEGIN\n";
    for (const std::string_view prefix : {"ix", "sx"}) {
        const std::string index = objectName(prefix, from.table, from.column);
        sql += "IF to_regclass(" + quoteText(quotedName(index)) +
               ") IS NOT NULL THEN\n    ALTER INDEX " + quotedName(index) + " RENAME TO " +
               quotedName(objectName(prefix, to.table, to.column)) + ";\nEND IF;\n";
    }
    const std::string key = objectName("fk", from.table, from.column);
    return sql + "IF EXISTS (SELECT 1 FROM pg_constraint WHERE conrelid = to_regclass(" +
           quoteText(quotedName(table)) + ") AND conname = " + quoteText(key) +
           ") THEN\n    ALTER TABLE " + quotedName(table) + " RENAME CONSTRAINT " +
           quotedName(key) + " TO " + quotedName(objectName("fk", to.table, to.column)) +
           ";\nEND IF;\nEND $$";
}

// "id", "title"
std::string nameList(const std::vector<std::string>& names) {
    std::string list;
    for (const std::string& name : names) {
        list += (list.empty() ? "" : ", ") + quotedName(name);
    }
    return list;
}

std::string parameter(std::size_t number) {
    return "$" + std::to_string(number);
}

// "a" = $first AND "b" = $first+1
std::string keysEqual(const std::vector<std::string>& keys, std::size_t first) {
    std::string condition;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        condition += (i == 0 ? "" : " AND ") + quotedName(keys[i]) + " = " + parameter(first + i);
    }
    return condition;
}

std::string where(const std::string& condition) {
    return condition.empty() ? std::string() : " WHERE " + condition;
}

// Строки, в которые перенос запишет значение: оно переводится, а поле пусто или, с overwrite,
// в нём другое значение.
std::string writtenRows(const MoveQuery& move) {
    const std::string field = quotedName(move.field);
    const std::string& value = move.value.value;
    return "(" + value + " IS NOT NULL AND (" + field + " IS NULL" +
           (move.overwrite ? " OR " + field + " IS DISTINCT FROM " + value : std::string()) + "))";
}

// "2026-12-17 10:20:30.5+00" - так PostgreSQL показывает время в поясе UTC.
std::optional<kernel::DateTime> parseDateTime(std::string text) {
    constexpr std::size_t kDateLength = 10;
    constexpr std::string_view kUtc = "+00";
    if (text.size() <= kDateLength || !text.ends_with(kUtc)) {
        return std::nullopt;
    }
    text[kDateLength] = 'T';
    text.replace(text.size() - kUtc.size(), kUtc.size(), "Z");
    return kernel::DateTime::parse(text);
}

std::optional<std::int64_t> parseInteger(const std::string& text) {
    std::int64_t number = 0;
    const char* end = text.data() + text.size();
    const auto [parsed, error] = std::from_chars(text.data(), end, number);
    if (error != std::errc() || parsed != end) {
        return std::nullopt;
    }
    return number;
}

std::optional<bool> parseBoolean(const std::string& text) {
    if (text == "t" || text == "f") {
        return text == "t";
    }
    return std::nullopt;
}

bool isTextual(ColumnKind kind) noexcept {
    return kind == ColumnKind::String || kind == ColumnKind::Text;
}

// Тип для разбора текста pg_input_is_valid. Размер не указан: укорачивание и переполнение
// проверяются так же, как у других пар.
std::optional<std::string> parsedType(ColumnKind kind) {
    switch (kind) {
    case ColumnKind::Boolean:
        return "boolean";
    case ColumnKind::Integer:
        return "bigint";
    case ColumnKind::Date:
        return "date";
    case ColumnKind::DateTime:
        return "timestamptz";
    case ColumnKind::Uuid:
        return "uuid";
    case ColumnKind::Decimal:
    case ColumnKind::String:
    case ColumnKind::Text:
    case ColumnKind::Other:
        break;
    }
    return std::nullopt;
}

// Условие, что платформа прочитает значение: PostgreSQL допускает infinity и любые годы, а
// kernel::Date и DateTime - только от 0001 до 9999. Пусто - читаются все значения типа.
std::string withinYears(const std::string& value, ColumnKind kind) {
    if (kind == ColumnKind::Date) {
        return value + " BETWEEN '0001-01-01'::date AND '9999-12-31'::date";
    }
    if (kind == ColumnKind::DateTime) {
        return value + " >= '0001-01-01 00:00+00'::timestamptz AND " + value +
               " < '10000-01-01 00:00+00'::timestamptz";
    }
    return {};
}

// Значение текстом, для перевода в строку или текст.
std::optional<std::string> asText(const std::string& value, ColumnKind kind) {
    switch (kind) {
    case ColumnKind::Boolean:
    case ColumnKind::Integer:
    case ColumnKind::Decimal:
    case ColumnKind::Date:
    case ColumnKind::Uuid:
        return value + "::text";
    case ColumnKind::DateTime:
        // Как DateTime::toString.
        return "to_char(" + value + " AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"')";
    case ColumnKind::String:
    case ColumnKind::Text:
    case ColumnKind::Other:
        break;
    }
    return std::nullopt;
}

template <typename T>
kernel::Value requireParsed(const std::optional<T>& value, const std::string& text) {
    if (!value) {
        throw StorageError("Не удалось прочитать значение из базы: \"" + text + "\"");
    }
    return *value;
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
            for (std::string& statement : indexStatements(table.name, column)) {
                statements.push_back(std::move(statement));
            }
        }
    }
    // Внешние ключи - когда есть все таблицы.
    for (const TableDefinition& table : tables) {
        for (const ColumnDefinition& column : table.columns) {
            if (column.reference) {
                statements.push_back(foreignKeyStatement(table.name, column));
            }
        }
    }
    return statements;
}

std::vector<std::string> PostgresDialect::renameTable(const TableDefinition& actual,
                                                      const std::string& newName) const {
    std::vector<std::string> statements = {"ALTER TABLE " + quotedName(actual.name) +
                                           " RENAME TO " + quotedName(newName)};
    for (const ColumnDefinition& column : actual.columns) {
        if (column.primaryKey) {
            // Имя первичному ключу при создании таблицы дал PostgreSQL: "<таблица>_pkey".
            const std::string key = objectName("pk", newName, column.name);
            statements.push_back(
                "DO $$\nDECLARE old_key name;\nBEGIN\n"
                "SELECT conname INTO old_key FROM pg_constraint WHERE conrelid = to_regclass(" +
                quoteText(quotedName(newName)) + ") AND contype = 'p';\n" +
                "IF old_key IS NOT NULL AND old_key <> " + quoteText(key) + " THEN\n" +
                "    EXECUTE format('ALTER TABLE %I RENAME CONSTRAINT %I TO %I', " +
                quoteText(newName) + ", old_key, " + quoteText(key) + ");\nEND IF;\nEND $$");
        }
        if (column.indexed || column.sorted || column.reference) {
            statements.push_back(
                renameColumnObjects(newName, {actual.name, column.name}, {newName, column.name}));
        }
    }
    return statements;
}

std::vector<std::string> PostgresDialect::dropTables(const std::vector<std::string>& tables) const {
    if (tables.empty()) {
        return {};
    }
    return {"DROP TABLE " + nameList(tables)};
}

std::vector<std::string> PostgresDialect::addColumn(const std::string& table,
                                                    const ColumnDefinition& column) const {
    std::vector<std::string> statements = {"ALTER TABLE " + quotedName(table) + " ADD COLUMN " +
                                           columnSql(column)};
    for (std::string& statement : indexStatements(table, column)) {
        statements.push_back(std::move(statement));
    }
    if (column.reference) {
        statements.push_back(foreignKeyStatement(table, column));
    }
    return statements;
}

std::vector<std::string> PostgresDialect::renameColumn(const std::string& table,
                                                       const std::string& column,
                                                       const std::string& newName) const {
    return {
        "ALTER TABLE " + quotedName(table) + " RENAME COLUMN " + quotedName(column) + " TO " +
            quotedName(newName),
        renameColumnObjects(table, {table, column}, {table, newName}),
    };
}

std::vector<std::string>
PostgresDialect::changeColumnType(const std::string& table, const std::string& column,
                                  const ColumnType& type,
                                  const std::optional<std::string>& value) const {
    const std::string name = typeName(type);
    return {"ALTER TABLE " + quotedName(table) + " ALTER COLUMN " + quotedName(column) + " TYPE " +
            name + " USING (" + value.value_or("NULL") + ")::" + name};
}

std::vector<std::string> PostgresDialect::dropNotNull(const std::string& table,
                                                      const std::string& column) const {
    return {"ALTER TABLE " + quotedName(table) + " ALTER COLUMN " + quotedName(column) +
            " DROP NOT NULL"};
}

std::vector<std::string> PostgresDialect::createIndex(const std::string& table,
                                                      const ColumnDefinition& column) const {
    return indexStatements(table, column);
}

std::vector<std::string> PostgresDialect::dropIndex(const std::string& table,
                                                    const std::string& column) const {
    return {"DROP INDEX IF EXISTS " + quotedName(objectName("ix", table, column)) + ", " +
            quotedName(objectName("sx", table, column))};
}

std::vector<std::string> PostgresDialect::addReference(const std::string& table,
                                                       const ColumnDefinition& column) const {
    return {foreignKeyStatement(table, column)};
}

std::vector<std::string> PostgresDialect::dropReference(const std::string& table,
                                                        const std::string& column) const {
    return {"ALTER TABLE " + quotedName(table) + " DROP CONSTRAINT IF EXISTS " +
            quotedName(objectName("fk", table, column))};
}

// Каждое выражение определено для любого значения: ALTER TABLE ... USING не должен падать на
// середине таблицы. Ветви CASE вычисляются по порядку, поэтому приведение после проверки
// pg_input_is_valid ошибки не даёт.
std::optional<Conversion> PostgresDialect::conversion(const std::string& column,
                                                      const ColumnType& from,
                                                      const ColumnType& to) const {
    constexpr const char* kMaxInteger = "9223372036854775807";
    const std::string value = quotedName(column);
    const std::string length = std::to_string(to.maxLength);
    const std::string scale = std::to_string(to.scale);
    // Наименьшее по модулю число, которое в тип уже не помещается: 10 в степени числа целых цифр.
    const std::string limit =
        "1" + std::string(static_cast<std::size_t>(std::max(to.precision - to.scale, 0)), '0');
    const auto fitting = [&length](const std::string& text) {
        return Conversion{"CASE WHEN length(" + text + ") <= " + length + " THEN " + text + " END",
                          "length(" + text + ") > " + length};
    };

    if (isTextual(from.kind)) {
        const std::string text = "btrim(" + value + ")";
        if (to.kind == ColumnKind::Text) {
            return Conversion{value, "FALSE"};
        }
        if (to.kind == ColumnKind::String) {
            return Conversion{"left(" + value + ", " + length + ")",
                              "length(" + value + ") > " + length};
        }
        if (to.kind == ColumnKind::Decimal) {
            const std::string valid = "pg_input_is_valid(" + text + ", 'numeric')";
            const std::string number = text + "::numeric";
            return Conversion{"CASE WHEN NOT " + valid + " THEN NULL WHEN abs(" + number + ") < " +
                                  limit + " THEN trunc(" + number + ", " + scale + ") END",
                              "CASE WHEN " + valid + " THEN " + number + " <> trunc(" + number +
                                  ", " + scale + ") OR abs(" + number + ") >= " + limit +
                                  " ELSE TRUE END"};
        }
        const std::optional<std::string> parsed = parsedType(to.kind);
        if (!parsed) {
            return std::nullopt;
        }
        const std::string valid = "pg_input_is_valid(" + text + ", '" + *parsed + "')";
        const std::string result = text + "::" + *parsed;
        const std::string readable = withinYears(result, to.kind);
        if (readable.empty()) {
            return Conversion{"CASE WHEN " + valid + " THEN " + result + " END", "NOT " + valid};
        }
        return Conversion{"CASE WHEN NOT " + valid + " THEN NULL WHEN " + readable + " THEN " +
                              result + " END",
                          "CASE WHEN " + valid + " THEN NOT (" + readable + ") ELSE TRUE END"};
    }
    if (isTextual(to.kind)) {
        const std::optional<std::string> text = asText(value, from.kind);
        if (!text) {
            return std::nullopt;
        }
        return to.kind == ColumnKind::Text ? Conversion{*text, "FALSE"} : fitting(*text);
    }

    const auto is = [&from, &to](ColumnKind source, ColumnKind target) {
        return from.kind == source && to.kind == target;
    };
    if (is(ColumnKind::Decimal, ColumnKind::Decimal)) {
        const std::string cut = "trunc(" + value + ", " + scale + ")";
        return Conversion{"CASE WHEN abs(" + value + ") < " + limit + " THEN " + cut + " END",
                          value + " <> " + cut + " OR abs(" + value + ") >= " + limit};
    }
    if (is(ColumnKind::Integer, ColumnKind::Decimal)) {
        // Без numeric abs наименьшего целого переполнился бы.
        const std::string number = "abs(" + value + "::numeric)";
        return Conversion{"CASE WHEN " + number + " < " + limit + " THEN " + value + " END",
                          number + " >= " + limit};
    }
    if (is(ColumnKind::Decimal, ColumnKind::Integer)) {
        const std::string whole = "trunc(" + value + ")";
        const std::string size = "abs(" + value + ")";
        return Conversion{"CASE WHEN " + size + " <= " + kMaxInteger + " THEN " + whole + " END",
                          value + " <> " + whole + " OR " + size + " > " + kMaxInteger};
    }
    if (is(ColumnKind::Integer, ColumnKind::Boolean)) {
        return Conversion{value + " <> 0", value + " NOT IN (0, 1)"};
    }
    if (is(ColumnKind::Boolean, ColumnKind::Integer)) {
        return Conversion{"CASE WHEN " + value + " THEN 1 ELSE 0 END", "FALSE"};
    }
    if (is(ColumnKind::Date, ColumnKind::DateTime)) {
        return Conversion{"(" + value + "::timestamp AT TIME ZONE 'UTC')", "FALSE"};
    }
    if (is(ColumnKind::DateTime, ColumnKind::Date)) {
        const std::string local = "(" + value + " AT TIME ZONE 'UTC')";
        return Conversion{local + "::date", local + "::time <> '00:00'"};
    }
    return std::nullopt;
}

// Индексы и внешний ключ колонки PostgreSQL удаляет сам.
std::vector<std::string> PostgresDialect::dropColumn(const std::string& table,
                                                     const std::string& column) const {
    return {"ALTER TABLE " + quotedName(table) + " DROP COLUMN " + quotedName(column)};
}

std::string PostgresDialect::insertRow(const std::string& table,
                                       const std::vector<std::string>& columns) const {
    std::string values;
    for (std::size_t i = 1; i <= columns.size(); ++i) {
        values += (i == 1 ? "" : ", ") + parameter(i);
    }
    return "INSERT INTO " + quotedName(table) + " (" + nameList(columns) + ") VALUES (" + values +
           ")";
}

std::string PostgresDialect::insertRows(const std::string& table,
                                        const std::vector<std::string>& columns,
                                        std::size_t rowCount) const {
    std::string values;
    std::size_t number = 0;
    for (std::size_t row = 0; row < rowCount; ++row) {
        values += row == 0 ? "(" : ", (";
        for (std::size_t column = 0; column < columns.size(); ++column) {
            values += (column == 0 ? "" : ", ") + parameter(++number);
        }
        values += ')';
    }
    return "INSERT INTO " + quotedName(table) + " (" + nameList(columns) + ") VALUES " + values;
}

std::size_t PostgresDialect::maxParameters() const noexcept {
    return 65535;
}

std::string PostgresDialect::updateRow(const std::string& table,
                                       const std::vector<std::string>& columns) const {
    std::string assignments;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        assignments += (i == 0 ? "" : ", ") + quotedName(columns[i]) + " = " + parameter(i + 1);
    }
    return "UPDATE " + quotedName(table) + " SET " + assignments +
           " WHERE \"id\" = " + parameter(columns.size() + 1);
}

std::string PostgresDialect::deleteRow(const std::string& table) const {
    return "DELETE FROM " + quotedName(table) + " WHERE \"id\" = $1";
}

std::string PostgresDialect::selectRecord(const std::string& table,
                                          const std::vector<std::string>& columns,
                                          RowLock lock) const {
    return "SELECT " + nameList(columns) + " FROM " + quotedName(table) + " WHERE \"id\" = $1" +
           (lock == RowLock::ForUpdate ? " FOR NO KEY UPDATE" : "");
}

std::string PostgresDialect::selectByIds(const std::string& table,
                                         const std::vector<std::string>& columns,
                                         std::size_t count) const {
    std::string ids;
    for (std::size_t i = 1; i <= count; ++i) {
        ids += (i == 1 ? "" : ", ") + parameter(i);
    }
    return "SELECT " + nameList(columns) + " FROM " + quotedName(table) + " WHERE \"id\" IN (" +
           ids + ")";
}

std::string PostgresDialect::selectByText(const std::string& table,
                                          const std::string& column) const {
    return "SELECT \"id\" FROM " + quotedName(table) + " WHERE lower(" + quotedName(column) +
           ") = lower($1) ORDER BY \"id\"";
}

std::string PostgresDialect::selectPartRows(const std::string& table,
                                            const std::vector<std::string>& columns) const {
    return "SELECT " + nameList(columns) + " FROM " + quotedName(table) +
           " WHERE \"record_id\" = $1 ORDER BY \"line_number\", \"id\"";
}

// Представление - вложенным запросом: он выполняется только для строк, которые попали в часть, и
// всегда по первичному ключу. Соединение планировщик мог бы начать с чтения всей таблицы.
std::string PostgresDialect::selectList(const ListSelect& list) const {
    const auto column = [](const std::string& name) { return "t." + quotedName(name); };
    std::string columns;
    for (const ListSelect::Column& item : list.columns) {
        const std::string name = column(item.name);
        columns += columns.empty() ? "" : ", ";
        if (item.maxLength > 0) {
            const std::string length = std::to_string(item.maxLength);
            columns += "CASE WHEN length(" + name + ") > " + length + " THEN left(" + name + ", " +
                       length + ") || '…' ELSE " + name + " END";
        } else {
            columns += name;
        }
        if (!item.presentation.empty()) {
            columns += ", (SELECT p." + quotedName(item.presentation) + " FROM " +
                       quotedName(item.target) + " p WHERE p.\"id\" = " + name + ")";
        }
    }

    std::size_t parameters = 0;
    const auto next = [&parameters] { return parameter(++parameters); };
    std::vector<std::string> conditions;
    for (const ListSelect::Condition& condition : list.conditions) {
        const std::string name = column(condition.column);
        switch (condition.comparison) {
        case kernel::Comparison::Equal:
            conditions.push_back(name + " = " + next());
            break;
        case kernel::Comparison::NotEqual:
            conditions.push_back(name + " IS DISTINCT FROM " + next());
            break;
        case kernel::Comparison::Greater:
            conditions.push_back(name + " > " + next());
            break;
        case kernel::Comparison::Less:
            conditions.push_back(name + " < " + next());
            break;
        case kernel::Comparison::Empty:
            conditions.push_back(name + " IS NULL");
            break;
        case kernel::Comparison::NotEmpty:
            conditions.push_back(name + " IS NOT NULL");
            break;
        case kernel::Comparison::Contains:
            conditions.push_back("strpos(lower(" + name + "), lower(" + next() + ")) > 0");
            break;
        }
    }
    if (!list.withDeleted) {
        conditions.push_back("NOT t.\"deleted\"");
    }
    const bool byId = list.sort == kernel::kRecordId;
    const std::string sort = column(list.sort);
    if (!byId) {
        conditions.push_back(sort + (list.emptySort ? " IS NULL" : " IS NOT NULL"));
    }
    if (list.after) {
        const std::string direction = list.descending ? " < " : " > ";
        if (byId || list.emptySort) {
            conditions.push_back("t.\"id\"" + direction + next());
        } else {
            const std::string value = next();
            conditions.push_back("(" + sort + ", t.\"id\")" + direction + "(" + value + ", " +
                                 next() + ")");
        }
    }
    std::string condition;
    for (const std::string& item : conditions) {
        condition += (condition.empty() ? "" : " AND ") + item;
    }
    const std::string direction = list.descending ? " DESC" : "";
    return "SELECT " + columns + " FROM " + quotedName(list.table) + " t" + where(condition) +
           " ORDER BY " + (byId ? std::string() : sort + direction + ", ") + "t.\"id\"" +
           direction + " LIMIT " + std::to_string(list.limit);
}

std::string PostgresDialect::selectChanges() const {
    return std::string("SELECT \"version\", \"commit_id\", \"changed_by\", \"changed_at\" "
                       "FROM ") +
           quotedName(kChangeTable) +
           " WHERE \"record\" = $1 AND \"record_id\" = $2 AND \"version\" BETWEEN $3 AND $4 "
           "ORDER BY \"version\"";
}

std::string PostgresDialect::selectChangeValues() const {
    return std::string("SELECT c.\"version\", v.\"table_name\", v.\"row_id\", v.\"column_name\", "
                       "v.\"old_value\", v.\"new_value\" FROM ") +
           quotedName(kChangeValueTable) + " v JOIN " + quotedName(kChangeTable) +
           " c ON c.\"id\" = v.\"change_id\""
           " WHERE c.\"record\" = $1 AND c.\"record_id\" = $2"
           " AND c.\"version\" BETWEEN $3 AND $4"
           " ORDER BY c.\"version\", v.\"table_name\", v.\"row_id\" NULLS FIRST, v.\"column_name\"";
}

std::string PostgresDialect::selectCommit() const {
    return std::string("SELECT \"record\", \"record_id\", \"version\", \"changed_by\", "
                       "\"changed_at\" FROM ") +
           quotedName(kChangeTable) + " WHERE \"commit_id\" = $1 ORDER BY \"id\"";
}

std::string PostgresDialect::selectAccounts() const {
    return "SELECT u.\"id\", u.\"name\", u.\"deleted\", p.\"hash\" FROM " +
           quotedName(kernel::PlatformUser::kRecordName) + " u LEFT JOIN " +
           quotedName(kPasswordTable) +
           " p ON p.\"user_id\" = u.\"id\" WHERE lower(u.\"login\") = lower($1) ORDER BY u.\"id\"";
}

std::string PostgresDialect::selectUserRights() const {
    const std::string user = quotedName(kernel::PlatformUser::kRecordName);
    const std::string roles = quotedName(kernel::tablePartTableName(
        kernel::PlatformUser::kRecordName, kernel::PlatformUser::kRoles));
    const std::string role = quotedName(kernel::PlatformRole::kRecordName);
    const std::string rights = quotedName(kernel::tablePartTableName(
        kernel::PlatformRole::kRecordName, kernel::PlatformRole::kRights));
    return "SELECT r.\"id\", p.\"record\", p.\"read\", p.\"change\", p.\"mark_deleted\" FROM " +
           user + " u JOIN " + roles + " ur ON ur.\"record_id\" = u.\"id\" JOIN " + role +
           " r ON r.\"id\" = ur.\"role\" AND NOT r.\"deleted\" LEFT JOIN " + rights +
           " p ON p.\"record_id\" = r.\"id\" WHERE u.\"id\" = $1 AND NOT u.\"deleted\"";
}

std::string PostgresDialect::quoteName(std::string_view name) const {
    return quotedName(name);
}

std::string PostgresDialect::selectRows(const std::string& table,
                                        const std::vector<std::string>& columns,
                                        const std::vector<std::string>& orderBy) const {
    return "SELECT " + nameList(columns) + " FROM " + quotedName(table) +
           (orderBy.empty() ? std::string() : " ORDER BY " + nameList(orderBy));
}

std::string PostgresDialect::selectByKeys(const std::string& table,
                                          const std::vector<std::string>& columns,
                                          const std::vector<std::string>& keys) const {
    return "SELECT " + nameList(columns) + " FROM " + quotedName(table) + where(keysEqual(keys, 1));
}

std::string PostgresDialect::updateByKeys(const std::string& table,
                                          const std::vector<std::string>& columns,
                                          const std::vector<std::string>& keys) const {
    std::string assignments;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        assignments += (i == 0 ? "" : ", ") + quotedName(columns[i]) + " = " + parameter(i + 1);
    }
    return "UPDATE " + quotedName(table) + " SET " + assignments +
           where(keysEqual(keys, columns.size() + 1));
}

std::string PostgresDialect::deleteByKeys(const std::string& table,
                                          const std::vector<std::string>& keys) const {
    return "DELETE FROM " + quotedName(table) + where(keysEqual(keys, 1));
}

std::string PostgresDialect::filled(const std::string& column) const {
    return quotedName(column) + " IS NOT NULL";
}

std::string PostgresDialect::changedBy(const std::string& column,
                                       const Conversion& conversion) const {
    return "(" + filled(column) + " AND (" + conversion.changed + "))";
}

std::string PostgresDialect::dangling(const std::string& column, const std::string& table) const {
    const std::string value = quotedName(column);
    return "(" + value + " IS NOT NULL AND NOT EXISTS (SELECT 1 FROM " + quotedName(table) +
           " WHERE \"id\" = " + value + "))";
}

std::string PostgresDialect::countRows(const std::string& table,
                                       const std::string& condition) const {
    return "SELECT count(*) FROM " + quotedName(table) + where(condition);
}

std::string PostgresDialect::deleteRows(const std::string& table,
                                        const std::string& condition) const {
    return "DELETE FROM " + quotedName(table) + where(condition);
}

std::string PostgresDialect::clearColumn(const std::string& table, const std::string& column,
                                         const std::string& condition) const {
    return "UPDATE " + quotedName(table) + " SET " + quotedName(column) + " = NULL" +
           where(condition);
}

std::string PostgresDialect::copyColumn(const std::string& table, const std::string& from,
                                        const std::string& to) const {
    return "UPDATE " + quotedName(table) + " SET " + quotedName(to) + " = " + quotedName(from);
}

std::optional<Conversion> PostgresDialect::moveValue(const ColumnDefinition& source,
                                                     const ColumnDefinition& target) const {
    const std::optional<Conversion> converted =
        source.type == target.type
            ? std::optional<Conversion>(Conversion{quotedName(source.name), "FALSE"})
            : conversion(source.name, source.type, target.type);
    if (!converted) {
        return std::nullopt;
    }
    std::string value = "(" + converted->value + ")";
    if (target.reference) {
        value = "CASE WHEN EXISTS (SELECT 1 FROM " + quotedName(target.reference->table) +
                " WHERE \"id\" = " + value + ") THEN " + value + " END";
    }
    return Conversion{value, "(" + converted->changed + ") IS TRUE"};
}

std::string PostgresDialect::countMove(const MoveQuery& move) const {
    const std::string written = writtenRows(move);
    const std::string& value = move.value.value;
    const std::string& changed = move.value.changed;
    const auto sum = [](const std::string& condition) {
        return "coalesce(sum(CASE WHEN " + condition + " THEN 1 ELSE 0 END), 0)";
    };
    return "SELECT " + sum(written + " AND NOT " + changed) + ", " +
           sum(written + " AND " + changed) + ", " + sum(written + " AND " + filled(move.field)) +
           ", " + sum(value + " IS NULL") + ", " + sum(value + " IS NOT NULL AND NOT " + written) +
           " FROM " + quotedName(move.table) + where(filled(move.column));
}

std::string PostgresDialect::selectMove(const MoveQuery& move, bool tablePart) const {
    return std::string("SELECT \"id\", ") + (tablePart ? "\"record_id\", " : "") +
           move.value.value + " FROM " + quotedName(move.table) +
           where(filled(move.column) + " AND " + writtenRows(move)) + " ORDER BY \"id\"";
}

std::optional<std::string> PostgresDialect::toText(const kernel::Value& value) const {
    using Text = std::optional<std::string>;
    return std::visit(detail::Overloaded{
                          [](std::monostate) { return Text(); },
                          [](bool flag) { return Text(flag ? "true" : "false"); },
                          [](std::int64_t number) { return Text(std::to_string(number)); },
                          [](const std::string& text) { return Text(text); },
                          // Decimal, Date, DateTime, Uuid.
                          [](const auto& other) { return Text(other.toString()); },
                      },
                      value);
}

kernel::Value PostgresDialect::fromText(const std::optional<std::string>& text,
                                        ColumnKind kind) const {
    if (!text) {
        return {};
    }
    switch (kind) {
    case ColumnKind::Boolean:
        return requireParsed(parseBoolean(*text), *text);
    case ColumnKind::Integer:
        return requireParsed(parseInteger(*text), *text);
    case ColumnKind::Decimal:
        return requireParsed(kernel::Decimal::parse(*text), *text);
    case ColumnKind::String:
    case ColumnKind::Text:
        return *text;
    case ColumnKind::Date:
        return requireParsed(kernel::Date::parse(*text), *text);
    case ColumnKind::DateTime:
        return requireParsed(parseDateTime(*text), *text);
    case ColumnKind::Uuid:
        return requireParsed(kernel::Uuid::parse(*text), *text);
    case ColumnKind::Other:
        break;
    }
    throw StorageError("Неизвестный тип колонки");
}

} // namespace platform::storage::postgres
