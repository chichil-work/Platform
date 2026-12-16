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
using platform::storage::test::TemporaryDatabase;
using platform::storage::test::uniqueDatabaseName;

namespace {

std::string setting(PostgresConnection& connection, const std::string& name) {
    pqxx::nontransaction query(connection.native());
    return query.query_value<std::string>("SHOW " + name);
}

} // namespace

TEST(DatabaseServer, RejectsUriAddress) {
    EXPECT_THROW(DatabaseServer::create(DatabaseEngine::PostgreSql, "postgres://localhost"),
                 StorageError);
}

TEST(DatabaseServer, ReportsUnavailableServer) {
    const auto server = DatabaseServer::create(DatabaseEngine::PostgreSql, "host=/nonexistent");
    EXPECT_THROW(server->version(), StorageError);
}

TEST(DatabaseServer, RejectsInvalidDatabaseNames) {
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

TEST_F(DatabaseTest, ReportsVersion) {
    EXPECT_EQ(server()->version().find("PostgreSQL "), 0U);
}

TEST_F(DatabaseTest, CreatesConnectsAndDrops) {
    const auto postgres = server();
    const std::string name = uniqueDatabaseName();
    EXPECT_FALSE(postgres->databaseExists(name));

    postgres->createDatabase(name);
    EXPECT_TRUE(postgres->databaseExists(name));
    EXPECT_FALSE(postgres->connect(name)->serverVersion().empty());

    postgres->dropDatabase(name);
    EXPECT_FALSE(postgres->databaseExists(name));
}

TEST_F(DatabaseTest, RejectsDuplicateDatabase) {
    const TemporaryDatabase database(server());
    EXPECT_THROW(server()->createDatabase(database.name()), StorageError);
}

TEST_F(DatabaseTest, ReportsMissingDatabase) {
    const std::string name = uniqueDatabaseName();
    EXPECT_THROW(server()->dropDatabase(name), StorageError);
    EXPECT_THROW(server()->connect(name), StorageError);
}

TEST_F(DatabaseTest, UsesUtf8AndUtc) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    auto& postgres = dynamic_cast<PostgresConnection&>(*connection);
    EXPECT_EQ(postgres.native().dbname(), database.name());
    EXPECT_EQ(setting(postgres, "server_encoding"), "UTF8");
    EXPECT_EQ(setting(postgres, "client_encoding"), "UTF8");
    EXPECT_EQ(setting(postgres, "TimeZone"), "UTC");
}

TEST_F(DatabaseTest, FailedStatementRollsBackPreviousOnes) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    EXPECT_THROW(connection->execute({"CREATE TABLE a (x INT)", "WRONG"}), StorageError);
    // Таблицы нет, а подключение осталось рабочим.
    EXPECT_NO_THROW(connection->execute({"CREATE TABLE a (x INT)"}));
}
