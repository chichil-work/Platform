#include "PostgresConnection.hpp"

#include "../TranslateErrors.hpp"

namespace platform::storage::postgres {

PostgresConnection::PostgresConnection(const std::string& connectionString)
    : connection_(detail::translateErrors("Не удалось подключиться к PostgreSQL", [&] {
          return pqxx::connection(connectionString +
                                  " client_encoding=UTF8 application_name=platform");
      })) {
    execute({"SET TIME ZONE 'UTC'"});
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

void PostgresConnection::execute(const std::vector<std::string>& statements) {
    detail::translateErrors("Ошибка PostgreSQL", [&] {
        pqxx::work transaction(connection_);
        for (const std::string& statement : statements) {
            transaction.exec(statement);
        }
        transaction.commit();
    });
}

pqxx::connection& PostgresConnection::native() noexcept {
    return connection_;
}

} // namespace platform::storage::postgres
