#include "PostgresServer.hpp"

#include "../TranslateErrors.hpp"
#include "PostgresConnection.hpp"
#include "PostgresTransaction.hpp"
#include <platform/kernel/RecordDescriptor.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace platform::storage::postgres {

namespace {

// Есть на любом сервере PostgreSQL. Через неё создаются и удаляются остальные базы.
constexpr const char* kMaintenanceDatabase = "postgres";
// SQLSTATE object_in_use: к удаляемой базе подключены.
constexpr const char* kObjectInUse = "55006";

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

// Поля DatabaseSession из pg_stat_activity по порядку.
constexpr const char* kSessionColumns =
    "pid, coalesce(application_name, ''), coalesce(usename, ''), coalesce(host(client_addr), ''), "
    "coalesce(to_char(backend_start, 'YYYY-MM-DD HH24:MI:SS'), '')";

DatabaseSession readSession(const pqxx::row& row) {
    return {row[0].as<int>(), row[1].as<std::string>(), row[2].as<std::string>(),
            row[3].as<std::string>(), row[4].as<std::string>()};
}

// Подключения к базе, кроме своего.
std::vector<DatabaseSession> sessionsOf(PostgresConnection& connection, const std::string& name) {
    return detail::translateErrors("Не удалось прочитать подключения к базе \"" + name + "\"", [&] {
        pqxx::nontransaction query(connection.native());
        const std::string sql = std::string("SELECT ") + kSessionColumns +
                                " FROM pg_stat_activity WHERE datname = " + query.quote(name) +
                                " AND pid <> pg_backend_pid() ORDER BY pid";
        std::vector<DatabaseSession> sessions;
        for (const auto& row : query.exec(sql)) {
            sessions.push_back(readSession(row));
        }
        return sessions;
    });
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

std::uint64_t PostgresServer::databaseSize(const std::string& name) const {
    requireValidName(name);
    PostgresConnection connection(connectionString(kMaintenanceDatabase));
    return detail::translateErrors("Не удалось узнать размер базы \"" + name + "\"", [&] {
        pqxx::nontransaction query(connection.native());
        const std::string sql = "SELECT pg_database_size(" + query.quote(name) + ")";
        return query.query_value<std::uint64_t>(sql);
    });
}

void PostgresServer::dropDatabase(const std::string& name) const {
    requireValidName(name);
    PostgresConnection connection(connectionString(kMaintenanceDatabase));
    const std::string context = "Не удалось удалить базу \"" + name + "\"";
    try {
        pqxx::nontransaction command(connection.native());
        // Закрывающиеся подключения PostgreSQL ждёт до 5 секунд, оставшиеся - чужие.
        command.exec("DROP DATABASE " + command.quote_name(name));
        command.commit();
    } catch (const pqxx::sql_error& error) {
        if (error.sqlstate() != kObjectInUse) {
            throw StorageError(context + ": " + error.what());
        }
        throw DatabaseInUse(context + ": к ней подключены", sessionsOf(connection, name));
    } catch (const std::exception& error) {
        throw StorageError(context + ": " + error.what());
    }
}

void PostgresServer::renameDatabase(const std::string& name, const std::string& newName) const {
    requireValidName(name);
    requireValidName(newName);
    PostgresConnection connection(connectionString(kMaintenanceDatabase));
    detail::translateErrors("Не удалось переименовать базу \"" + name + "\"", [&] {
        pqxx::nontransaction command(connection.native());
        command.exec("ALTER DATABASE " + command.quote_name(name) + " RENAME TO " +
                     command.quote_name(newName));
        command.commit();
    });
}

std::unique_ptr<Connection> PostgresServer::connect(const std::string& database,
                                                    const std::string& application) const {
    requireValidName(database);
    return std::make_unique<PostgresConnection>(connectionString(database), application);
}

std::optional<DatabaseSession> PostgresServer::tablesLockHolder(const std::string& database) const {
    requireValidName(database);
    PostgresConnection connection(connectionString(kMaintenanceDatabase));
    const std::string context = "Не удалось узнать, кто держит базу \"" + database + "\"";
    return detail::translateErrors(context, [&]() -> std::optional<DatabaseSession> {
        pqxx::nontransaction query(connection.native());
        // Ключ pg_try_advisory_lock(bigint) лежит в двух колонках: старшая и младшая половины.
        const std::string sql = std::string("SELECT ") + kSessionColumns +
                                " FROM pg_stat_activity WHERE pid IN (SELECT pid FROM pg_locks "
                                "WHERE locktype = 'advisory' AND granted AND objsubid = 1 "
                                "AND (classid::bigint << 32) + objid::bigint = " +
                                std::to_string(kTablesLockKey) +
                                " AND database = (SELECT oid FROM pg_database WHERE datname = " +
                                query.quote(database) + "))";
        const pqxx::result rows = query.exec(sql);
        if (rows.empty()) {
            return std::nullopt;
        }
        return readSession(rows.front());
    });
}

std::string PostgresServer::connectionString(const std::string& database) const {
    // Из повторяющихся параметров libpq берёт последний, поэтому база всегда та, что запрошена.
    return address_ + " dbname=" + database;
}

} // namespace platform::storage::postgres
