#include "PostgresConnection.hpp"

#include "../TranslateErrors.hpp"
#include "PostgresTransaction.hpp"

namespace platform::storage::postgres {

PostgresConnection::PostgresConnection(const std::string& connectionString)
    : connection_(detail::translateErrors("Не удалось подключиться к PostgreSQL", [&] {
          return pqxx::connection(connectionString +
                                  " client_encoding=UTF8 application_name=platform");
      })) {
    // На этот вид дат рассчитан разбор в PostgresDialect.
    execute({"SET TIME ZONE 'UTC'", "SET datestyle = 'ISO, YMD'"});
}

std::string PostgresConnection::serverVersion() {
    return detail::translateErrors("Не удалось узнать версию PostgreSQL", [this] {
        pqxx::nontransaction query(connection_);
        return "PostgreSQL " + query.query_value<std::string>("SHOW server_version");
    });
}

const SqlDialect& PostgresConnection::dialect() const noexcept {
    return dialect_;
}

std::unique_ptr<Transaction> PostgresConnection::begin() {
    return detail::translateErrors("Не удалось начать транзакцию", [this] {
        return std::make_unique<PostgresTransaction>(connection_);
    });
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
