#include "TestDatabase.hpp"
#include "TestSchema.hpp"
#include <platform/storage/CompareTables.hpp>
#include <platform/storage/DraftMigrations.hpp>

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

std::string draft(const Tables& actual) {
    const auto schema = makeTestSchema();
    return draftMigrations(compareTables(schema, actual), schema, {});
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

} // namespace

TEST(CompareTables, FindsNothingInSameTables) {
    const auto schema = makeTestSchema();
    Tables tables = describeTables(schema);
    // Чужая таблица и журнал миграций не мешают.
    tables.push_back({"audit_log"});
    tables.push_back({"platform__migration"});
    EXPECT_TRUE(compareTables(schema, tables).empty());
    EXPECT_EQ(draft(tables), "");
}

TEST(CompareTables, IgnoresColumnOrder) {
    const auto schema = makeTestSchema();
    Tables tables = describeTables(schema);
    auto& columns = tableNamed(tables, "trade_product").columns;
    std::reverse(columns.begin(), columns.end());
    EXPECT_TRUE(compareTables(schema, tables).empty());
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

TEST(DraftMigrations, AddsColumn) {
    Tables tables = describeTables(makeTestSchema());
    removeColumn(tables, "trade_product", "price");
    EXPECT_EQ(draft(tables),
              "// Модуль trade. Проверьте, назовите шаг и добавьте его в конец шагов модуля.\n"
              "{1,\n"
              " \"change_me\",\n"
              " {\n"
              "     AddColumn{\"trade_product\", "
              "fieldColumn({\"price\", FieldType::decimal(15, 2)})},\n"
              " }},\n");
}

TEST(DraftMigrations, NumbersStepAfterExistingOnes) {
    const auto schema = makeTestSchema();
    Tables tables = describeTables(schema);
    removeColumn(tables, "trade_product", "price");
    const std::vector<ModuleMigrations> migrations = {
        {"trade", {{1, "first", {}}, {2, "second", {}}}}};
    EXPECT_TRUE(contains(draftMigrations(compareTables(schema, tables), schema, migrations),
                         "{3,\n \"change_me\""));
}

TEST(DraftMigrations, CreatesTablesOfEachModuleSeparately) {
    const std::string text = draft({});
    EXPECT_TRUE(contains(text, "recordTable(\"platform_user\", FieldSet({"));
    EXPECT_TRUE(contains(text, "tablePartTable(\"trade_receipt\", \"lines\", FieldSet({"));
    // Поле заказчика добавляет его модуль, а не trade.
    EXPECT_TRUE(contains(text, "     AddColumn{\"trade_product\", fieldColumn({\"acme_discount\", "
                               "FieldType::decimal(5, 2)})},\n"));
    EXPECT_LT(text.find("// Модуль acme"), text.find("acme_discount"));
    // Служебные колонки добавит сама recordTable.
    EXPECT_FALSE(contains(text, "created_by"));
    EXPECT_FALSE(contains(text, "record_id"));
}

TEST(DraftMigrations, LeavesRenameToDeveloper) {
    Tables tables = describeTables(makeTestSchema());
    columnNamed(tables, "trade_product", "price").name = "cost";
    const std::string text = draft(tables);
    EXPECT_TRUE(contains(text, "// RenameColumn{\"trade_product\", \"cost\", \"price\"},\n"));
    EXPECT_TRUE(contains(text, "// AddColumn{\"trade_product\""));
    EXPECT_TRUE(contains(text, "// DropColumn{\"trade_product\", \"cost\"},\n"));
}

TEST(DraftMigrations, ChangesTypeOnlyWithoutDataLoss) {
    Tables tables = describeTables(makeTestSchema());
    columnNamed(tables, "trade_product", "title").type.maxLength = 50;
    EXPECT_TRUE(contains(draft(tables),
                         "     ChangeColumnType{\"trade_product\", \"title\", "
                         "{ColumnKind::String, 0, 0, 50}, {ColumnKind::String, 0, 0, 100}},\n"));

    columnNamed(tables, "trade_product", "title").type.maxLength = 200;
    const std::string text = draft(tables);
    EXPECT_FALSE(contains(text, "ChangeColumnType"));
    EXPECT_TRUE(contains(text, "// trade_product.title: string(200) -> string(100)"));
}

TEST(DraftMigrations, ExplainsMissingIndex) {
    Tables tables = describeTables(makeTestSchema());
    columnNamed(tables, "trade_product", "unit").indexed = false;
    const std::string text = draft(tables);
    EXPECT_TRUE(contains(text, "по описанию reference(\"trade_unit\"), с индексом.\n"));
    EXPECT_TRUE(contains(text, "нужен ExecuteSql"));
    EXPECT_FALSE(contains(text, "перенос данных"));
}

TEST(DraftMigrations, DropsPartBeforeItsRecord) {
    Tables tables = describeTables(makeTestSchema());
    tables.push_back({"trade_old"});
    tables.push_back({"trade_old__lines"});
    const std::string text = draft(tables);
    const auto part = text.find("DropTable{\"trade_old__lines\"}");
    const auto record = text.find("DropTable{\"trade_old\"}");
    ASSERT_NE(part, std::string::npos);
    ASSERT_NE(record, std::string::npos);
    EXPECT_LT(part, record);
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
