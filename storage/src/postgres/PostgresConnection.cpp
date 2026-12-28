#include "PostgresConnection.hpp"

#include "../TranslateErrors.hpp"
#include "PostgresTransaction.hpp"

#include <exception>
#include <string>

namespace platform::storage::postgres {

PostgresConnection::PostgresConnection(const std::string& connectionString,
                                       const std::string& application)
    : connection_(detail::translateErrors("Не удалось подключиться к PostgreSQL", [&] {
          return pqxx::connection(connectionString + " client_encoding=UTF8");
      })) {
    // На этот вид дат рассчитан разбор в PostgresDialect.
    execute({"SET TIME ZONE 'UTC'", "SET datestyle = 'ISO, YMD'",
             "SET application_name = " + connection_.quote(application)});
}

std::string PostgresConnection::serverVersion() {
    return detail::translateErrors("Не удалось узнать версию PostgreSQL", [this] {
        pqxx::nontransaction query(connection_);
        return "PostgreSQL " + query.query_value<std::string>("SHOW server_version");
    });
}

bool PostgresConnection::isAlive() noexcept {
    try {
        pqxx::nontransaction query(connection_);
        query.exec("SELECT 1");
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool PostgresConnection::isOpen() const noexcept {
    return connection_.is_open();
}

const SqlDialect& PostgresConnection::dialect() const noexcept {
    return dialect_;
}

std::unique_ptr<Transaction> PostgresConnection::begin() {
    return detail::translateErrors("Не удалось начать транзакцию", [this] {
        return std::make_unique<PostgresTransaction>(connection_);
    });
}

std::unique_ptr<Transaction> PostgresConnection::beginSnapshot() {
    return detail::translateErrors("Не удалось начать транзакцию", [this] {
        return std::make_unique<PostgresTransaction>(connection_,
                                                     PostgresTransaction::Mode::Snapshot);
    });
}

bool PostgresConnection::tryLockTables() {
    return detail::translateErrors("Не удалось заблокировать таблицы базы", [this] {
        pqxx::nontransaction query(connection_);
        const std::string key = std::to_string(kTablesLockKey);
        return query.query_value<bool>("SELECT pg_try_advisory_lock(" + key + ")");
    });
}

void PostgresConnection::limitIdleTransactions(std::chrono::milliseconds limit) {
    execute({"SET idle_in_transaction_session_timeout = " + std::to_string(limit.count())});
}

void PostgresConnection::execute(const std::vector<std::string>& statements) {
    const auto transaction = begin();
    for (const std::string& statement : statements) {
        transaction->execute(statement);
    }
    transaction->commit();
}

pqxx::connection& PostgresConnection::native() noexcept {
    return connection_;
}

} // namespace platform::storage::postgres
