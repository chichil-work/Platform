#include "TestDatabase.hpp"
#include "postgres/PostgresConnection.hpp"
#include "postgres/Pqxx.hpp"
#include <platform/storage/StorageError.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

using platform::storage::DatabaseEngine;
using platform::storage::DatabaseServer;
using platform::storage::StorageError;
using platform::storage::postgres::PostgresConnection;
using platform::storage::test::DatabaseTest;
using platform::storage::test::uniqueDatabaseName;

namespace {

std::string setting(PostgresConnection& connection, const std::string& name) {
    pqxx::nontransaction query(connection.native());
    return query.query_value<std::string>("SHOW " + name);
}

} // namespace

TEST(DatabaseServer, RejectsWrongAddressAndNames) {
    {
        SCOPED_TRACE("адрес в виде URI");
        EXPECT_THROW(DatabaseServer::create(DatabaseEngine::PostgreSql, "postgres://localhost"),
                     StorageError);
    }
    {
        SCOPED_TRACE("сервер недоступен");
        const auto server = DatabaseServer::create(DatabaseEngine::PostgreSql, "host=/nonexistent");
        EXPECT_THROW(server->version(), StorageError);
    }
    {
        SCOPED_TRACE("неверное имя базы");
        const auto server = DatabaseServer::create(DatabaseEngine::PostgreSql, "host=/nonexistent");
        const std::vector<std::string> invalid = {
            "", "Trade", "торговля", "a b", "a;b", "a host=other", std::string(64, 'a'),
        };
        for (const std::string& name : invalid) {
            try {
                server->createDatabase(name);
                ADD_FAILURE() << "имя принято: " << name;
            } catch (const StorageError& error) {
                // Отклонено само имя, а не подключение.
                EXPECT_NE(std::string(error.what()).find("Неверное имя"), std::string::npos)
                    << error.what();
            }
            EXPECT_THROW(server->dropDatabase(name), StorageError) << name;
            EXPECT_THROW(server->databaseExists(name), StorageError) << name;
            EXPECT_THROW(server->connect(name), StorageError) << name;
        }
    }
}

TEST_F(DatabaseTest, CreatesConnectsAndDropsOnce) {
    const auto postgres = server();
    EXPECT_EQ(postgres->version().find("PostgreSQL "), 0U);
    const std::string name = uniqueDatabaseName();
    EXPECT_FALSE(postgres->databaseExists(name));

    postgres->createDatabase(name);
    EXPECT_TRUE(postgres->databaseExists(name));
    EXPECT_THROW(postgres->createDatabase(name), StorageError);
    {
        const auto connection = postgres->connect(name);
        EXPECT_FALSE(connection->serverVersion().empty());
        auto& native = dynamic_cast<PostgresConnection&>(*connection);
        EXPECT_EQ(native.native().dbname(), name);
        EXPECT_EQ(setting(native, "server_encoding"), "UTF8");
        EXPECT_EQ(setting(native, "client_encoding"), "UTF8");
        EXPECT_EQ(setting(native, "TimeZone"), "UTC");

        EXPECT_THROW(connection->execute({"CREATE TABLE a (x INT)", "WRONG"}), StorageError);
        // Таблицы нет, а подключение осталось рабочим.
        EXPECT_NO_THROW(connection->execute({"CREATE TABLE a (x INT)"}));
    }

    postgres->dropDatabase(name);
    EXPECT_FALSE(postgres->databaseExists(name));
    EXPECT_THROW(postgres->dropDatabase(name), StorageError);
    EXPECT_THROW(postgres->connect(name), StorageError);
}
