#include "PostgresServer.hpp"

#include "../TranslateErrors.hpp"
#include "PostgresConnection.hpp"
#include <platform/kernel/RecordDescriptor.hpp>

#include <utility>

namespace platform::storage::postgres {

namespace {

// Есть на любом сервере PostgreSQL. Через неё создаются и удаляются остальные базы.
constexpr const char* kMaintenanceDatabase = "postgres";

void requireValidName(const std::string& name) {
    if (!kernel::isValidName(name)) {
        throw StorageError("Неверное имя базы: \"" + name + "\"");
    }
}

} // namespace

PostgresServer::PostgresServer(std::string address) : address_(std::move(address)) {
    if (address_.find("://") != std::string::npos) {
        throw StorageError(
            "Адрес вида postgres://... не поддерживается, нужен \"host=... user=...\"");
    }
}

std::string PostgresServer::version() const {
    return PostgresConnection(connectionString(kMaintenanceDatabase)).serverVersion();
}

bool PostgresServer::databaseExists(const std::string& name) const {
    requireValidName(name);
    PostgresConnection connection(connectionString(kMaintenanceDatabase));
    return detail::translateErrors("Не удалось проверить базу \"" + name + "\"", [&] {
        pqxx::nontransaction query(connection.native());
        return query.query_value<bool>(
            "SELECT EXISTS (SELECT 1 FROM pg_database WHERE datname = " + query.quote(name) + ")");
    });
}

void PostgresServer::createDatabase(const std::string& name,
                                    const std::string& templateDatabase) const {
    requireValidName(name);
    if (!templateDatabase.empty()) {
        requireValidName(templateDatabase);
    }
    PostgresConnection connection(connectionString(kMaintenanceDatabase));
    detail::translateErrors("Не удалось создать базу \"" + name + "\"", [&] {
        // CREATE DATABASE нельзя выполнять внутри транзакции.
        pqxx::nontransaction command(connection.native());
        command.exec("CREATE DATABASE " + command.quote_name(name) + " ENCODING 'UTF8' TEMPLATE " +
                     (templateDatabase.empty() ? std::string("template0")
                                               : command.quote_name(templateDatabase)));
        command.commit();
    });
}

void PostgresServer::dropDatabase(const std::string& name) const {
    requireValidName(name);
    PostgresConnection connection(connectionString(kMaintenanceDatabase));
    detail::translateErrors("Не удалось удалить базу \"" + name + "\"", [&] {
        pqxx::nontransaction command(connection.native());
        command.exec("DROP DATABASE " + command.quote_name(name));
        command.commit();
    });
}

std::unique_ptr<Connection> PostgresServer::connect(const std::string& database) const {
    requireValidName(database);
    return std::make_unique<PostgresConnection>(connectionString(database));
}

std::string PostgresServer::connectionString(const std::string& database) const {
    // Из повторяющихся параметров libpq берёт последний, поэтому база всегда та, что запрошена.
    return address_ + " dbname=" + database;
}

} // namespace platform::storage::postgres
