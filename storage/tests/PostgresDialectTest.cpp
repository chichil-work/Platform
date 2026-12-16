#include "postgres/PostgresDialect.hpp"

#include "TestDatabase.hpp"
#include "TestSchema.hpp"
#include "postgres/PostgresConnection.hpp"
#include "postgres/Pqxx.hpp"
#include <platform/storage/StorageError.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace platform::storage;
using platform::storage::postgres::PostgresConnection;
using platform::storage::postgres::PostgresDialect;
using platform::storage::test::DatabaseTest;
using platform::storage::test::makeTestSchema;
using platform::storage::test::TemporaryDatabase;

namespace {

const std::string kAdministrator = "'00000000-0000-8000-8000-000000000001'";
const std::string kSystem = "'00000000-0000-8000-8000-000000000003'";

// Служебные колонки и их значения для INSERT.
const std::string kServiceColumns =
    "id, version, deleted, created_by, created_at, updated_by, updated_at";

std::string serviceValues(const std::string& id, const std::string& user) {
    return id + ", 1, false, " + user + ", now(), " + user + ", now()";
}

// Встроенных пользователей создаёт Система, она же - автор собственной записи.
std::string insertUsers() {
    return "INSERT INTO platform_user (" + kServiceColumns + ", name) VALUES (" +
           serviceValues(kSystem, kSystem) + ", 'Система'), (" +
           serviceValues(kAdministrator, kSystem) + ", 'Администратор')";
}

} // namespace

TEST(PostgresDialect, BuildsTable) {
    TableDefinition table{"trade_product"};
    ColumnDefinition id{"id", {ColumnKind::Uuid}};
    id.notNull = true;
    id.primaryKey = true;
    ColumnDefinition unit{"unit", {ColumnKind::Uuid}};
    unit.indexed = true;
    unit.reference = ColumnReference{"trade_unit"};
    table.columns = {id, {"price", {ColumnKind::Decimal, 15, 2}}, unit};

    const std::vector<std::string> statements = PostgresDialect().createTables({table});
    ASSERT_EQ(statements.size(), 3U);
    EXPECT_EQ(statements[0], "CREATE TABLE \"trade_product\" (\n"
                             "    \"id\" UUID NOT NULL PRIMARY KEY,\n"
                             "    \"price\" NUMERIC(15, 2),\n"
                             "    \"unit\" UUID\n"
                             ")");
    EXPECT_EQ(statements[1],
              "CREATE INDEX \"ix_trade_product__unit\" ON \"trade_product\" (\"unit\")");
    EXPECT_EQ(statements[2], "ALTER TABLE \"trade_product\" ADD CONSTRAINT "
                             "\"fk_trade_product__unit\" FOREIGN KEY (\"unit\") REFERENCES "
                             "\"trade_unit\" (\"id\") DEFERRABLE INITIALLY DEFERRED");
}

TEST_F(DatabaseTest, CreatesAllTables) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    const auto tables = describeTables(makeTestSchema());
    connection->execute(connection->dialect().createTables(tables));

    std::size_t columns = 0;
    for (const TableDefinition& table : tables) {
        columns += table.columns.size();
    }
    pqxx::nontransaction query(dynamic_cast<PostgresConnection&>(*connection).native());
    EXPECT_EQ(query.query_value<std::size_t>("SELECT count(*) FROM information_schema.tables "
                                             "WHERE table_schema = 'public'"),
              tables.size());
    EXPECT_EQ(query.query_value<std::size_t>("SELECT count(*) FROM information_schema.columns "
                                             "WHERE table_schema = 'public'"),
              columns);
}

// Имена длиннее 63 байт PostgreSQL обрезает, и они совпали бы.
TEST_F(DatabaseTest, LongNamesDoNotClash) {
    const std::string prefix(60, 'a');
    TableDefinition table{prefix};
    for (const std::string& suffix : {std::string("x"), std::string("y")}) {
        ColumnDefinition column{prefix + suffix, {ColumnKind::Text}};
        column.indexed = true;
        table.columns.push_back(column);
    }
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    EXPECT_NO_THROW(connection->execute(connection->dialect().createTables({table})));
}

TEST_F(DatabaseTest, DatabaseProtectsReferences) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    connection->execute(connection->dialect().createTables(describeTables(makeTestSchema())));

    const std::string unit = "'0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a01'";
    const std::string product = "'0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a02'";
    const std::string insertUnit = "INSERT INTO trade_unit (" + kServiceColumns +
                                   ", title) VALUES (" + serviceValues(unit, kAdministrator) +
                                   ", 'шт')";
    const std::string insertProduct =
        "INSERT INTO trade_product (" + kServiceColumns + ", title, unit) VALUES (" +
        serviceValues(product, kAdministrator) + ", 'Болт', " + unit + ")";

    // Автора нет в platform_user.
    EXPECT_THROW(connection->execute({insertUnit}), StorageError);
    connection->execute({insertUsers()});
    // Единицы нет.
    EXPECT_THROW(connection->execute({insertProduct}), StorageError);
    // В одной транзакции порядок не важен.
    EXPECT_NO_THROW(connection->execute({insertProduct, insertUnit}));
    // На единицу ссылается товар.
    EXPECT_THROW(connection->execute({"DELETE FROM trade_unit"}), StorageError);
}

TEST_F(DatabaseTest, DeletingRecordDeletesItsLines) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    connection->execute(connection->dialect().createTables(describeTables(makeTestSchema())));

    const std::string receipt = "'0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a03'";
    const std::string line = "'0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a04'";
    connection->execute({
        insertUsers(),
        "INSERT INTO trade_receipt (" + kServiceColumns + ") VALUES (" +
            serviceValues(receipt, kAdministrator) + ")",
        "INSERT INTO trade_receipt__lines (id, record_id, line_number) VALUES (" + line + ", " +
            receipt + ", 1)",
    });
    connection->execute({"DELETE FROM trade_receipt"});

    pqxx::nontransaction query(dynamic_cast<PostgresConnection&>(*connection).native());
    EXPECT_EQ(query.query_value<int>("SELECT count(*) FROM trade_receipt__lines"), 0);
}
