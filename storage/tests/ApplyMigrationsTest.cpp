#include "TestDatabase.hpp"
#include <platform/storage/ApplyMigrations.hpp>
#include <platform/storage/StorageError.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace platform::storage;
using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::storage::test::DatabaseTest;
using platform::storage::test::TemporaryDatabase;

namespace {

using Steps = std::vector<std::string>;

ExecuteSql sql(std::string text) {
    return {{{DatabaseEngine::PostgreSql, std::move(text)}}};
}

const std::string kSystem = "'00000000-0000-8000-8000-000000000003'";
const std::string kUnit = "'0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a01'";
const std::string kProduct = "'0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a02'";

std::string insertRecord(const std::string& table, const std::string& id,
                         const std::string& columns, const std::string& values) {
    return "INSERT INTO " + table +
           " (id, version, deleted, created_by, created_at, updated_by, updated_at, " + columns +
           ") VALUES (" + id + ", 1, false, " + kSystem + ", now(), " + kSystem + ", now(), " +
           values + ")";
}

// Создаёт таблицу пользователей и Систему, на которую ссылаются остальные записи.
ModuleMigrations platformModule() {
    return {"platform",
            {{1,
              "create_tables",
              {CreateTables{
                   {recordTable("platform_user", FieldSet({{"name", FieldType::string(100)}}))}},
               sql(insertRecord("platform_user", kSystem, "name", "'Система'"))}}}};
}

// Первая версия: товар и единица с данными.
ModuleMigrations tradeModule() {
    return {"trade",
            {{1,
              "create_tables",
              {CreateTables{{
                   recordTable("trade_product", FieldSet({
                                                    {"title", FieldType::string(50)},
                                                    {"price", FieldType::decimal(10, 2)},
                                                    {"unit", FieldType::reference("trade_unit")},
                                                })),
                   recordTable("trade_unit", FieldSet({{"title", FieldType::string(50)}})),
               }},
               sql(insertRecord("trade_unit", kUnit, "title", "'шт'")),
               sql(insertRecord("trade_product", kProduct, "title, price, unit",
                                "'Болт', 12.50, " + kUnit))}}}};
}

void addStep(ModuleMigrations& migrations, std::string name,
             std::vector<MigrationOperation> operations) {
    const int number = static_cast<int>(migrations.steps.size()) + 1;
    migrations.steps.push_back({number, std::move(name), std::move(operations)});
}

// Выполняет шаги и фиксирует транзакцию.
MigrationReport migrateWithReport(Connection& connection,
                                  const std::vector<ModuleMigrations>& modules) {
    const auto transaction = connection.begin();
    MigrationReport report = applyMigrations(*transaction, connection.dialect(), modules);
    transaction->commit();
    return report;
}

Steps migrate(Connection& connection, const std::vector<ModuleMigrations>& modules) {
    return migrateWithReport(connection, modules).applied;
}

// Первое значение первой строки.
std::string queryValue(Connection& connection, const std::string& text) {
    const auto transaction = connection.begin();
    return transaction->query(text).at(0).at(0).value_or("NULL");
}

} // namespace

TEST_F(DatabaseTest, MigratesEmptyDatabaseOnce) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    const std::vector<ModuleMigrations> modules = {platformModule(), tradeModule()};

    EXPECT_EQ(migrate(*connection, modules),
              (Steps{"platform/0001 create_tables", "trade/0001 create_tables"}));
    EXPECT_EQ(queryValue(*connection, "SELECT title FROM trade_product"), "Болт");
    EXPECT_EQ(queryValue(*connection, "SELECT count(*) FROM platform__migration"), "2");

    EXPECT_EQ(migrate(*connection, modules), Steps{});
}

TEST_F(DatabaseTest, AppliesOnlyNewStepsAndKeepsData) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    ModuleMigrations trade = tradeModule();
    migrate(*connection, {platformModule(), trade});

    addStep(trade, "rename_price",
            {RenameColumn{"trade_product", "price", "base_price"},
             AddColumn{"trade_product", fieldColumn({"weight", FieldType::decimal(10, 3)})},
             ChangeColumnType{"trade_product",
                              "title",
                              {ColumnKind::String, 0, 0, 50},
                              {ColumnKind::String, 0, 0, 200}}});
    const ModuleMigrations acme{
        "acme",
        {{1,
          "add_discount",
          {AddColumn{"trade_product", fieldColumn({"acme_discount", FieldType::decimal(5, 2)})}},
          {{"trade", 2}}}}};

    EXPECT_EQ(migrate(*connection, {platformModule(), trade, acme}),
              (Steps{"trade/0002 rename_price", "acme/0001 add_discount"}));
    EXPECT_EQ(queryValue(*connection, "SELECT base_price FROM trade_product"), "12.50");
    EXPECT_EQ(queryValue(*connection, "SELECT weight FROM trade_product"), "NULL");
    EXPECT_EQ(queryValue(*connection, "SELECT acme_discount FROM trade_product"), "NULL");
    EXPECT_EQ(queryValue(*connection, "SELECT character_maximum_length FROM "
                                      "information_schema.columns WHERE table_name = "
                                      "'trade_product' AND column_name = 'title'"),
              "200");
}

TEST_F(DatabaseTest, FailedStepRollsBackAllSteps) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    ModuleMigrations trade = tradeModule();
    migrate(*connection, {platformModule(), trade});

    addStep(trade, "rename_price", {RenameColumn{"trade_product", "price", "base_price"}});
    addStep(trade, "broken", {DropColumn{"trade_product", "missing"}});
    try {
        migrate(*connection, {platformModule(), trade});
        ADD_FAILURE() << "ошибки нет";
    } catch (const StorageError& error) {
        EXPECT_NE(std::string(error.what()).find("trade/0003 broken"), std::string::npos)
            << error.what();
    }
    EXPECT_EQ(queryValue(*connection, "SELECT price FROM trade_product"), "12.50");
    EXPECT_EQ(queryValue(*connection, "SELECT count(*) FROM platform__migration"), "2");
}

TEST_F(DatabaseTest, BrokenReferenceIsReportedWithStep) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    ModuleMigrations trade = tradeModule();
    addStep(trade, "lose_unit", {sql("DELETE FROM trade_unit")});
    try {
        migrate(*connection, {platformModule(), trade});
        ADD_FAILURE() << "ошибки нет";
    } catch (const StorageError& error) {
        EXPECT_NE(std::string(error.what()).find("trade/0002 lose_unit"), std::string::npos)
            << error.what();
    }
}

TEST_F(DatabaseTest, RejectsChangedStep) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    ModuleMigrations trade = tradeModule();
    migrate(*connection, {platformModule(), trade});

    trade.steps[0].operations.emplace_back(DropColumn{"trade_product", "price"});
    EXPECT_THROW(migrate(*connection, {platformModule(), trade}), StorageError);
}

TEST_F(DatabaseTest, RejectsDatabaseNewerThanServer) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    ModuleMigrations trade = tradeModule();
    addStep(trade, "drop_price", {DropColumn{"trade_product", "price"}});
    migrate(*connection, {platformModule(), trade});

    EXPECT_THROW(migrate(*connection, {platformModule(), tradeModule()}), StorageError);
    // Шаги удалённого модуля тоже неизвестны серверу.
    EXPECT_THROW(migrate(*connection, {platformModule()}), StorageError);
}

// Индекс и внешний ключ переезжают на новое имя, иначе старое осталось бы занятым.
TEST_F(DatabaseTest, RenamedReferenceFreesOldName) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    ModuleMigrations trade = tradeModule();
    addStep(
        trade, "split_unit",
        {RenameColumn{"trade_product", "unit", "base_unit"},
         AddColumn{"trade_product", fieldColumn({"unit", FieldType::reference("trade_unit")})}});
    migrate(*connection, {platformModule(), trade});

    EXPECT_EQ(queryValue(*connection, "SELECT count(*) FROM pg_indexes WHERE indexname IN "
                                      "('ix_trade_product__unit', 'ix_trade_product__base_unit')"),
              "2");
    EXPECT_EQ(queryValue(*connection, "SELECT count(*) FROM pg_constraint WHERE conname IN "
                                      "('fk_trade_product__unit', 'fk_trade_product__base_unit')"),
              "2");
}

TEST_F(DatabaseTest, DropsColumnsAndTables) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    ModuleMigrations trade = tradeModule();
    // Пока на единицу ссылается товар, таблицу удалить нельзя.
    addStep(trade, "drop_unit", {DropTable{"trade_unit"}});
    EXPECT_THROW(migrate(*connection, {platformModule(), trade}), StorageError);

    trade.steps[1].operations = {DropColumn{"trade_product", "unit"}, DropTable{"trade_unit"}};
    const MigrationReport report = migrateWithReport(*connection, {platformModule(), trade});
    EXPECT_EQ(report.losses,
              (std::vector<DataLoss>{{"trade/0002 drop_unit", "trade_product", "unit", 1},
                                     {"trade/0002 drop_unit", "trade_unit", "", 1}}));
    const auto transaction = connection->begin();
    EXPECT_TRUE(transaction->tableExists("trade_product"));
    EXPECT_FALSE(transaction->tableExists("trade_unit"));
}

TEST_F(DatabaseTest, DroppedColumnKeepsRecordsAndIsReported) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    ModuleMigrations trade = tradeModule();
    migrate(*connection, {platformModule(), trade});

    // Колонка weight пустая: предупреждать не о чем. Цена считается под новым именем.
    addStep(trade, "drop_price",
            {AddColumn{"trade_product", fieldColumn({"weight", FieldType::decimal(10, 3)})},
             DropColumn{"trade_product", "weight"},
             RenameColumn{"trade_product", "price", "old_price"},
             DropColumn{"trade_product", "old_price"}});
    const MigrationReport report = migrateWithReport(*connection, {platformModule(), trade});

    EXPECT_EQ(report.losses,
              (std::vector<DataLoss>{{"trade/0002 drop_price", "trade_product", "old_price", 1}}));
    EXPECT_EQ(queryValue(*connection, "SELECT title FROM trade_product WHERE id = " + kProduct),
              "Болт");
}

TEST_F(DatabaseTest, SecondServerWaitsForFirst) {
    const TemporaryDatabase database(server());
    const auto first = database.connect();
    const auto second = database.connect();
    const auto migrating = first->begin();
    migrating->lockDatabase();
    {
        const auto waiting = second->begin();
        waiting->execute("SET LOCAL lock_timeout = '100ms'");
        EXPECT_THROW(waiting->lockDatabase(), StorageError);
    }
    migrating->commit();
    EXPECT_NO_THROW(second->begin()->lockDatabase());
}

// История переименованного поля остаётся с ним, удалённое поле получает в журнале пометку шага.
TEST_F(DatabaseTest, ChangeJournalFollowsColumns) {
    const TemporaryDatabase database(server());
    const auto connection = database.connect();
    ModuleMigrations platform = platformModule();
    addStep(platform, "create_change_journal", {CreateTables{changeJournalTables()}});
    ModuleMigrations trade = tradeModule();
    migrate(*connection, {platform, trade});

    const std::string change = "'0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a03'";
    connection->execute(
        {"INSERT INTO platform_change VALUES (" + change + ", 'trade_product', " + kProduct +
             ", 2, " + change + ", " + kSystem + ", now())",
         "INSERT INTO platform_change_value (change_id, table_name, column_name, old_value, "
         "new_value) VALUES (" +
             change + ", 'trade_product', 'price', '10.00', '12.50'), (" + change +
             ", 'trade_product', 'title', 'Болт', 'Болт М6')"});

    addStep(trade, "change_fields",
            {RenameColumn{"trade_product", "price", "base_price"},
             DropColumn{"trade_product", "title"}});
    migrate(*connection, {platform, trade});
    EXPECT_EQ(queryValue(*connection, "SELECT string_agg(column_name, ', ' ORDER BY column_name) "
                                      "FROM platform_change_value"),
              "base_price, title (trade/0002)");
}
