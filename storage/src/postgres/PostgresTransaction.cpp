#include "PostgresTransaction.hpp"

#include "../TranslateErrors.hpp"

#include <utility>

namespace platform::storage::postgres {

namespace {

constexpr const char* kError = "Ошибка PostgreSQL";

} // namespace

PostgresTransaction::PostgresTransaction(pqxx::connection& connection) : work_(connection) {}

void PostgresTransaction::execute(const std::string& sql) {
    detail::translateErrors(kError, [&] { work_.exec(sql); });
}

std::vector<Transaction::Row> PostgresTransaction::query(const std::string& sql) {
    return detail::translateErrors(kError, [&] {
        const pqxx::result result = work_.exec(sql);
        std::vector<Row> rows;
        for (const auto& source : result) {
            Row row;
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
    });
}

bool PostgresTransaction::tableExists(const std::string& table) {
    return detail::translateErrors(kError, [&] {
        return work_.query_value<bool>("SELECT EXISTS (SELECT 1 FROM pg_tables WHERE schemaname = "
                                       "current_schema() AND tablename = " +
                                       work_.quote(table) + ")");
    });
}

void PostgresTransaction::lockDatabase() {
    // Число произвольное, но одно и то же у всех серверов платформы. Блокировка действует в
    // пределах одной базы.
    execute("SELECT pg_advisory_xact_lock(7305812946)");
}

void PostgresTransaction::checkReferences() {
    execute("SET CONSTRAINTS ALL IMMEDIATE");
    execute("SET CONSTRAINTS ALL DEFERRED");
}

void PostgresTransaction::commit() {
    detail::translateErrors(kError, [this] { work_.commit(); });
}

} // namespace platform::storage::postgres
