#include "TestDatabase.hpp"
#include "TestSchema.hpp"
#include <platform/storage/CompareTables.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace platform::storage;
using platform::storage::test::DatabaseTest;
using platform::storage::test::makeTestSchema;
using platform::storage::test::TemporaryDatabase;

namespace {

using Lines = std::vector<std::string>;
using Tables = std::vector<TableDefinition>;

Lines describe(const std::vector<TableDifference>& differences) {
    Lines lines;
    for (const TableDifference& difference : differences) {
        lines.push_back(describeDifference(difference));
    }
    return lines;
}

TableDefinition& tableNamed(Tables& tables, const std::string& name) {
    return *std::find_if(tables.begin(), tables.end(),
                         [&name](const TableDefinition& table) { return table.name == name; });
}

ColumnDefinition& columnNamed(Tables& tables, const std::string& table, const std::string& name) {
    auto& columns = tableNamed(tables, table).columns;
    return *std::find_if(columns.begin(), columns.end(),
                         [&name](const ColumnDefinition& column) { return column.name == name; });
}

void removeColumn(Tables& tables, const std::string& table, const std::string& name) {
    std::erase_if(tableNamed(tables, table).columns,
                  [&name](const ColumnDefinition& column) { return column.name == name; });
}

} // namespace

TEST(CompareTables, FindsNothingInSameTables) {
    {
        SCOPED_TRACE("чужие и служебные таблицы");
        const auto schema = makeTestSchema();
        Tables tables = describeTables(schema);
        // Чужая таблица и служебные таблицы реорганизации не мешают.
        tables.push_back({"audit_log"});
        tables.push_back({"platform__module"});
        tables.push_back({"platform__rename"});
        EXPECT_TRUE(compareTables(schema, tables).empty());
    }
    {
        SCOPED_TRACE("порядок колонок");
        const auto schema = makeTestSchema();
        Tables tables = describeTables(schema);
        auto& columns = tableNamed(tables, "trade_product").columns;
        std::reverse(columns.begin(), columns.end());
        EXPECT_TRUE(compareTables(schema, tables).empty());
    }
}

TEST(CompareTables, DescribesDifferences) {
    const auto schema = makeTestSchema();
    Tables tables = describeTables(schema);
    std::erase_if(
        tables, [](const TableDefinition& table) { return table.name == "trade_receipt__lines"; });
    removeColumn(tables, "trade_product", "price");
    columnNamed(tables, "trade_product", "unit").indexed = false;
    tableNamed(tables, "trade_unit").columns.push_back({"code", {ColumnKind::Text}});
    tables.push_back({"trade_old"});

    EXPECT_EQ(describe(compareTables(schema, tables)),
              (Lines{
                  "нет колонки trade_product.price",
                  "колонка trade_product.unit: в базе reference(\"trade_unit\"); по описанию "
                  "reference(\"trade_unit\"), с индексом",
                  "лишняя колонка trade_unit.code",
                  "нет таблицы trade_receipt__lines",
                  "лишняя таблица trade_old",
              }));
}

TEST_F(DatabaseTest, ReadsTablesExactlyAsDescribed) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    const auto schema = makeTestSchema();
    connection->execute(connection->dialect().createTables(describeTables(schema)));

    EXPECT_EQ(describe(compareTables(schema, connection->begin()->readTables())), Lines{});

    connection->execute({"ALTER TABLE trade_unit ADD COLUMN rank SMALLINT, "
                         "ALTER COLUMN title TYPE VARCHAR(40)"});
    EXPECT_EQ(describe(compareTables(schema, connection->begin()->readTables())),
              (Lines{
                  "колонка trade_unit.title: в базе string(40); по описанию string(50)",
                  "лишняя колонка trade_unit.rank",
              }));
}
