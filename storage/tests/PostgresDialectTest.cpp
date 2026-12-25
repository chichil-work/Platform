#include "postgres/PostgresDialect.hpp"

#include <platform/storage/StorageError.hpp>

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

using namespace platform::storage;
using platform::storage::postgres::PostgresDialect;

TEST(PostgresDialect, BuildsTables) {
    {
        SCOPED_TRACE("таблица, индексы и внешний ключ");
        TableDefinition table{"trade_product"};
        ColumnDefinition id{"id", {ColumnKind::Uuid}};
        id.notNull = true;
        id.primaryKey = true;
        ColumnDefinition unit{"unit", {ColumnKind::Uuid}};
        unit.indexed = true;
        unit.reference = ColumnReference{"trade_unit"};
        ColumnDefinition price{"price", {ColumnKind::Decimal, 15, 2}};
        price.sorted = true;
        table.columns = {id, price, unit};

        const std::vector<std::string> statements = PostgresDialect().createTables({table});
        ASSERT_EQ(statements.size(), 4U);
        EXPECT_EQ(statements[0], "CREATE TABLE \"trade_product\" (\n"
                                 "    \"id\" UUID NOT NULL PRIMARY KEY,\n"
                                 "    \"price\" NUMERIC(15, 2),\n"
                                 "    \"unit\" UUID\n"
                                 ")");
        EXPECT_EQ(
            statements[1],
            "CREATE INDEX \"sx_trade_product__price\" ON \"trade_product\" (\"price\", \"id\")");
        EXPECT_EQ(statements[2],
                  "CREATE INDEX \"ix_trade_product__unit\" ON \"trade_product\" (\"unit\")");
        EXPECT_EQ(statements[3], "ALTER TABLE \"trade_product\" ADD CONSTRAINT "
                                 "\"fk_trade_product__unit\" FOREIGN KEY (\"unit\") REFERENCES "
                                 "\"trade_unit\" (\"id\") DEFERRABLE INITIALLY DEFERRED");
    }
    {
        SCOPED_TRACE("длинные имена: PostgreSQL обрезал бы их до одинаковых");
        const std::string prefix(60, 'a');
        TableDefinition table{prefix};
        for (const char* suffix : {"x", "y"}) {
            ColumnDefinition column{prefix + suffix, {ColumnKind::Integer}};
            column.indexed = true;
            column.sorted = true;
            table.columns.push_back(column);
        }
        std::set<std::string> names;
        for (const std::string& statement : PostgresDialect().createTables({table})) {
            const std::string create = "CREATE INDEX \"";
            if (statement.starts_with(create)) {
                const std::string name = statement.substr(
                    create.size(), statement.find('"', create.size()) - create.size());
                EXPECT_LE(name.size(), 63U) << name;
                names.insert(name);
            }
        }
        EXPECT_EQ(names.size(), 4U);
    }
}

TEST(PostgresDialect, RejectsUnexpectedText) {
    const PostgresDialect dialect;
    EXPECT_THROW(dialect.fromText("infinity", ColumnKind::Date), StorageError);
    EXPECT_THROW(dialect.fromText("2026-12-17 10:20:30+03", ColumnKind::DateTime), StorageError);
    EXPECT_THROW(dialect.fromText("NaN", ColumnKind::Decimal), StorageError);
    EXPECT_THROW(dialect.fromText("12abc", ColumnKind::Integer), StorageError);
    EXPECT_THROW(dialect.fromText("x", ColumnKind::Boolean), StorageError);
}
