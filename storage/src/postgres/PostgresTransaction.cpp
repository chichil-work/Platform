#include "PostgresTransaction.hpp"

#include "../TranslateErrors.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace platform::storage::postgres {

namespace {

constexpr const char* kError = "Ошибка PostgreSQL";
// SQLSTATE foreign_key_violation и deadlock_detected.
constexpr const char* kForeignKeyViolation = "23503";
constexpr const char* kDeadlockDetected = "40P01";

// Выполняет запрос, превращая исключения libpqxx в исключения платформы.
template <typename Action> auto runQuery(Action action) {
    try {
        return action();
    } catch (const pqxx::sql_error& error) {
        const std::string message = error.what();
        if (error.sqlstate() == kForeignKeyViolation) {
            throw MissingReference("Ссылка на запись, которой нет: " + message);
        }
        if (error.sqlstate() == kDeadlockDetected) {
            throw Deadlock(std::string(kError) + ": " + message);
        }
        // Своего SQLSTATE у нехватки блокировок нет, а имя настройки PostgreSQL не переводит.
        if (message.find("max_locks_per_transaction") != std::string::npos) {
            throw StorageError("PostgreSQL не хватило блокировок: в базе слишком много таблиц для "
                               "его настроек. Увеличьте max_locks_per_transaction в "
                               "postgresql.conf и перезапустите PostgreSQL");
        }
        throw StorageError(std::string(kError) + ": " + message);
    } catch (const std::exception& error) {
        throw StorageError(std::string(kError) + ": " + error.what());
    }
}

// Одна строка на колонку. Индекс и внешний ключ учитываются, только если они из одной колонки,
// последним - индекс из колонки и id.
constexpr const char* kReadColumns = R"(
SELECT c.relname, a.attname, t.typname, a.atttypmod, a.attnotnull,
    EXISTS (SELECT 1 FROM pg_index i
            WHERE i.indrelid = c.oid AND i.indisprimary AND i.indnatts = 1
                AND i.indkey[0] = a.attnum),
    EXISTS (SELECT 1 FROM pg_index i
            WHERE i.indrelid = c.oid AND NOT i.indisprimary AND i.indnatts = 1
                AND i.indkey[0] = a.attnum AND i.indpred IS NULL),
    fk.target, fk.cascades,
    EXISTS (SELECT 1 FROM pg_index i
            JOIN pg_attribute k ON k.attrelid = c.oid AND k.attname = 'id'
            WHERE i.indrelid = c.oid AND NOT i.indisprimary AND i.indnatts = 2
                AND i.indkey[0] = a.attnum AND i.indkey[1] = k.attnum AND i.indpred IS NULL)
FROM pg_class c
JOIN pg_namespace n ON n.oid = c.relnamespace
JOIN pg_attribute a ON a.attrelid = c.oid
JOIN pg_type t ON t.oid = a.atttypid
LEFT JOIN LATERAL (
    SELECT r.relname AS target, k.confdeltype = 'c' AS cascades
    FROM pg_constraint k
    JOIN pg_class r ON r.oid = k.confrelid
    WHERE k.contype = 'f' AND k.conrelid = c.oid AND k.conkey = ARRAY[a.attnum]
    ORDER BY k.oid
    LIMIT 1
) fk ON true
WHERE c.relkind = 'r' AND n.nspname = current_schema()
    AND a.attnum > 0 AND NOT a.attisdropped
ORDER BY c.relname, a.attnum
)";

// modifier - atttypmod: длина строки или точность числа, -1 - не указаны.
ColumnType parseType(const std::string& name, int modifier) {
    constexpr int kHeaderSize = 4;
    const int size = modifier - kHeaderSize;
    if (name == "varchar" && size > 0) {
        return {ColumnKind::String, 0, 0, static_cast<std::size_t>(size)};
    }
    if (name == "numeric" && size > 0) {
        // Точность в старших 16 битах, дробная часть - в младших 11.
        return {ColumnKind::Decimal, size / 65536, size % 2048};
    }
    if (name == "bool") {
        return {ColumnKind::Boolean};
    }
    if (name == "int8") {
        return {ColumnKind::Integer};
    }
    if (name == "text") {
        return {ColumnKind::Text};
    }
    if (name == "date") {
        return {ColumnKind::Date};
    }
    if (name == "timestamptz") {
        return {ColumnKind::DateTime};
    }
    if (name == "uuid") {
        return {ColumnKind::Uuid};
    }
    return {ColumnKind::Other};
}

std::vector<Transaction::Row> toRows(const pqxx::result& result) {
    std::vector<Transaction::Row> rows;
    for (const auto& source : result) {
        Transaction::Row row;
        for (const auto& field : source) {
            if (field.is_null()) {
                row.emplace_back();
            } else {
                row.emplace_back(std::string(field.view()));
            }
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

bool isTrue(const std::optional<std::string>& value) {
    return value == "t";
}

// Строка результата kReadColumns без имени таблицы.
ColumnDefinition parseColumn(const Transaction::Row& row) {
    ColumnDefinition column{row.at(1).value(),
                            parseType(row.at(2).value(), std::stoi(row.at(3).value()))};
    column.notNull = isTrue(row.at(4));
    column.primaryKey = isTrue(row.at(5));
    column.indexed = isTrue(row.at(6));
    if (row.at(7)) {
        column.reference = ColumnReference{*row.at(7), isTrue(row.at(8))};
    }
    column.sorted = isTrue(row.at(9));
    return column;
}

} // namespace

PostgresTransaction::PostgresTransaction(pqxx::connection& connection, Mode mode)
    : work_(connection) {
    if (mode == Mode::Snapshot) {
        // Должна идти первой: снимок берётся при первом запросе транзакции.
        execute("SET TRANSACTION ISOLATION LEVEL REPEATABLE READ, READ ONLY");
    }
}

void PostgresTransaction::execute(const std::string& sql) {
    runQuery([&] { work_.exec(sql); });
}

std::vector<Transaction::Row> PostgresTransaction::query(const std::string& sql) {
    return runQuery([&] { return toRows(work_.exec(sql)); });
}

std::vector<Transaction::Row> PostgresTransaction::query(const std::string& sql,
                                                         const Row& parameters) {
    return runQuery([&] {
        pqxx::params values;
        for (const std::optional<std::string>& parameter : parameters) {
            if (parameter) {
                values.append(*parameter);
            } else {
                values.append();
            }
        }
        return toRows(execWithParameters(work_, sql, values));
    });
}

void PostgresTransaction::queryInBatches(
    const std::string& sql, std::size_t batchSize,
    const std::function<void(const std::vector<Row>&)>& consume) {
    if (batchSize == 0) {
        throw StorageError("Часть строк не может быть пустой");
    }
    // Курсор живёт до конца транзакции, если чтение прервётся исключением.
    execute("DECLARE platform_batches NO SCROLL CURSOR FOR " + sql);
    const std::string fetch =
        "FETCH FORWARD " + std::to_string(batchSize) + " FROM platform_batches";
    for (;;) {
        const std::vector<Row> rows = query(fetch);
        if (rows.empty()) {
            break;
        }
        consume(rows);
    }
    execute("CLOSE platform_batches");
}

bool PostgresTransaction::tableExists(const std::string& table) {
    return runQuery([&] {
        return work_.query_value<bool>("SELECT EXISTS (SELECT 1 FROM pg_tables WHERE schemaname = "
                                       "current_schema() AND tablename = " +
                                       work_.quote(table) + ")");
    });
}

std::vector<TableDefinition> PostgresTransaction::readTables() {
    const std::vector<Row> rows = query(kReadColumns);
    return detail::translateErrors("Не удалось прочитать устройство таблиц", [&rows] {
        std::vector<TableDefinition> tables;
        for (const Row& row : rows) {
            const std::string& table = row.at(0).value();
            if (tables.empty() || tables.back().name != table) {
                tables.push_back({table});
            }
            tables.back().columns.push_back(parseColumn(row));
        }
        return tables;
    });
}

void PostgresTransaction::lockDatabase() {
    // Число произвольное, но одно и то же у всех серверов платформы. Блокировка действует в
    // пределах одной базы.
    execute("SELECT pg_advisory_xact_lock(7305812946)");
}

bool PostgresTransaction::tryLockTables() {
    const std::string key = std::to_string(kTablesLockKey);
    return query("SELECT pg_try_advisory_xact_lock(" + key + ")").at(0).at(0) == "t";
}

void PostgresTransaction::lockForReading(const std::vector<std::string>& tables) {
    if (tables.empty()) {
        return;
    }
    std::string names;
    for (const std::string& table : tables) {
        names += (names.empty() ? "" : ", ") + work_.quote_name(table);
    }
    // Как у pg_dump: строки не блокируются, ALTER, TRUNCATE и DROP ждут конца транзакции.
    execute("LOCK TABLE " + names + " IN ACCESS SHARE MODE");
}

void PostgresTransaction::lockKey(const std::string& key) {
    // Ключ из двух чисел: такие блокировки не пересекаются с блокировками из одного числа.
    query("SELECT pg_advisory_xact_lock(7305, hashtext($1))", {key});
}

void PostgresTransaction::checkReferences() {
    runQuery([this] { work_.exec("SET CONSTRAINTS ALL IMMEDIATE"); });
    execute("SET CONSTRAINTS ALL DEFERRED");
}

void PostgresTransaction::commit() {
    runQuery([this] { work_.commit(); });
}

} // namespace platform::storage::postgres
