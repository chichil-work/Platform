#include "PostgresServer.hpp"

#include "../TranslateErrors.hpp"
#include "PostgresConnection.hpp"
#include <platform/kernel/RecordDescriptor.hpp>

#include <algorithm>
#include <cstddef>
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

bool isLocaleCharacter(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '-';
}

// Правила сортировки ICU, которые PostgreSQL получил при установке, называются "<язык>-x-icu".
bool hasIcuCollation(PostgresConnection& connection, const std::string& locale) {
    return detail::translateErrors("Не удалось проверить язык \"" + locale + "\"", [&] {
        pqxx::nontransaction query(connection.native());
        const std::string collation = query.quote(locale + "-x-icu");
        return query.query_value<bool>("SELECT EXISTS (SELECT 1 FROM pg_collation "
                                       "WHERE collprovider = 'i' AND collname = " +
                                       collation + ")");
    });
}

// PostgreSQL 16 на неизвестный язык ICU только предупреждает и создаёт базу с общими правилами,
// поэтому язык проверяется заранее.
void requireKnownLocale(PostgresConnection& connection, const std::string& locale) {
    constexpr std::size_t kMaxLocaleLength = 35;
    const bool wellFormed = locale.size() <= kMaxLocaleLength &&
                            std::all_of(locale.begin(), locale.end(), isLocaleCharacter);
    if (!wellFormed || !hasIcuCollation(connection, locale)) {
        throw StorageError("Язык \"" + locale +
                           "\" не поддерживается: у PostgreSQL нет для него правил сортировки ICU");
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

void PostgresServer::createDatabase(const std::string& name, const std::string& templateDatabase,
                                    const std::string& locale) const {
    requireValidName(name);
    if (!templateDatabase.empty()) {
        requireValidName(templateDatabase);
    }
    if (!templateDatabase.empty() && !locale.empty()) {
        // Копия наследует правила сортировки шаблона.
        throw StorageError("Язык задаётся только для новой пустой базы, а не для копии \"" +
                           templateDatabase + "\"");
    }
    PostgresConnection connection(connectionString(kMaintenanceDatabase));
    if (!locale.empty()) {
        requireKnownLocale(connection, locale);
    }
    detail::translateErrors("Не удалось создать базу \"" + name + "\"", [&] {
        // CREATE DATABASE нельзя выполнять внутри транзакции.
        pqxx::nontransaction command(connection.native());
        std::string sql = "CREATE DATABASE " + command.quote_name(name) + " ENCODING 'UTF8'";
        if (!locale.empty()) {
            sql += " LOCALE_PROVIDER icu ICU_LOCALE " + command.quote(locale);
        }
        sql += " TEMPLATE " + (templateDatabase.empty() ? std::string("template0")
                                                        : command.quote_name(templateDatabase));
        command.exec(sql);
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
