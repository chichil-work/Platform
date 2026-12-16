#include "InfobaseTest.hpp"
#include <platform/storage/StorageError.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

using platform::kernel::FieldType;
using platform::server::DataLossPolicy;
using platform::server::Infobase;
using platform::server::InfobaseState;
using platform::server::InfobaseStatus;
using platform::server::test::InfobaseTest;
using platform::storage::AddColumn;
using platform::storage::DropColumn;
using platform::storage::MigrationStep;
using platform::storage::RenameColumn;
using platform::storage::StorageError;

TEST_F(InfobaseTest, ListIsEmptyAtFirst) {
    EXPECT_TRUE(manager({}).list().empty());
    EXPECT_TRUE(manager({}).updateAll().empty());
}

TEST_F(InfobaseTest, CreatesSeveralInfobasesWithTables) {
    const std::string second = name_ + "b";
    manager(firstVersion()).create(second);
    manager(firstVersion()).create(name_);

    const std::vector<Infobase> infobases = manager({}).list();
    ASSERT_EQ(infobases.size(), 2U);
    EXPECT_EQ(infobases[0].name, name_);
    EXPECT_EQ(infobases[1].name, second);
    EXPECT_EQ(query(name_, "SELECT title FROM trade_product"), "Болт");
    EXPECT_EQ(query(second, "SELECT title FROM trade_product"), "Болт");
}

TEST_F(InfobaseTest, RejectsDuplicateAndInvalidNames) {
    auto infobases = manager({});
    infobases.create(name_);
    EXPECT_THROW(infobases.create(name_), StorageError);
    for (const std::string& name :
         {std::string(), std::string("Trade"), std::string("склад"), std::string("a b"),
          std::string("a'b"), std::string("a__b"), std::string(55, 'a')}) {
        EXPECT_THROW(infobases.create(name), StorageError) << name;
    }
    EXPECT_EQ(infobases.list().size(), 1U);
}

TEST_F(InfobaseTest, FailedCreationLeavesNothing) {
    const auto broken = withStep("broken", DropColumn{"trade_product", "missing"});
    EXPECT_THROW(manager(broken).create(name_), StorageError);
    EXPECT_FALSE(server()->databaseExists("infobase_" + name_));
    EXPECT_TRUE(manager({}).list().empty());
    // Имя осталось свободным.
    EXPECT_NO_THROW(manager(firstVersion()).create(name_));
}

TEST_F(InfobaseTest, DoesNotTouchUnknownDatabase) {
    const std::string database = "infobase_" + name_;
    server()->createDatabase(database);
    EXPECT_THROW(manager({}).create(name_), StorageError);
    EXPECT_TRUE(server()->databaseExists(database));
    server()->dropDatabase(database);
}

TEST_F(InfobaseTest, UpdatesTablesOnStart) {
    manager(firstVersion()).create(name_);
    auto updated =
        manager(withStep("rename_price", RenameColumn{"trade_product", "price", "cost"}));

    const std::vector<InfobaseStatus> statuses = updated.updateAll();
    ASSERT_EQ(statuses.size(), 1U);
    EXPECT_EQ(statuses[0].state, InfobaseState::Ready);
    EXPECT_EQ(statuses[0].report.applied, std::vector<std::string>{"trade/0002 rename_price"});
    EXPECT_EQ(query(name_, "SELECT cost FROM trade_product"), "12.50");

    EXPECT_TRUE(updated.updateAll().at(0).report.applied.empty());
}

TEST_F(InfobaseTest, DataLossNeedsConfirmation) {
    manager(firstVersion()).create(name_);
    auto updated = manager(withStep("drop_price", DropColumn{"trade_product", "price"}));

    const InfobaseStatus asked = updated.updateAll().at(0);
    EXPECT_EQ(asked.state, InfobaseState::NeedsConfirmation);
    ASSERT_EQ(asked.report.losses.size(), 1U);
    EXPECT_EQ(asked.report.losses[0].column, "price");
    EXPECT_EQ(asked.report.losses[0].count, 1);
    EXPECT_EQ(query(name_, "SELECT price FROM trade_product"), "12.50");

    EXPECT_EQ(updated.update(name_, DataLossPolicy::Allow).state, InfobaseState::Ready);
    EXPECT_EQ(query(name_, "SELECT title FROM trade_product"), "Болт");
    EXPECT_EQ(updated.updateAll().at(0).state, InfobaseState::Ready);
}

TEST_F(InfobaseTest, FailedInfobaseDoesNotStopOthers) {
    const std::string second = name_ + "b";
    manager(firstVersion()).create(name_);
    manager(firstVersion()).create(second);
    // Первая база пропала из СУБД.
    server()->dropDatabase("infobase_" + name_);

    const std::vector<InfobaseStatus> statuses = manager(firstVersion()).updateAll();
    ASSERT_EQ(statuses.size(), 2U);
    EXPECT_EQ(statuses[0].state, InfobaseState::Failed);
    EXPECT_FALSE(statuses[0].error.empty());
    EXPECT_EQ(statuses[1].state, InfobaseState::Ready);
}

TEST_F(InfobaseTest, UpdateRequiresKnownInfobase) {
    EXPECT_THROW(manager({}).update(name_, DataLossPolicy::Ask), StorageError);
}

TEST_F(InfobaseTest, ForgottenStepClosesInfobaseUntilItIsAdded) {
    const auto first = productSchema({{"title", FieldType::string(50)}});
    const auto second =
        productSchema({{"title", FieldType::string(50)}, {"weight", FieldType::decimal(10, 3)}});
    auto migrations = createTablesOf(first);
    manager(migrations, first).create(name_);

    // Поле в Record добавили, а шаг миграции - нет.
    auto forgotten = manager(migrations, second);
    const InfobaseStatus closed = forgotten.updateAll().at(0);
    EXPECT_EQ(closed.state, InfobaseState::TablesDiffer);
    EXPECT_EQ(closed.differences, std::vector<std::string>{"нет колонки trade_product.weight"});
    EXPECT_NE(forgotten.draftMigrations().find("AddColumn{\"trade_product\", fieldColumn({"
                                               "\"weight\", FieldType::decimal(10, 3)})}"),
              std::string::npos);
    // Новую базу с неполными таблицами сервер тоже не создаст.
    EXPECT_THROW(forgotten.create(name_ + "b"), StorageError);
    EXPECT_FALSE(server()->databaseExists("infobase_" + name_ + "b"));

    // Шаг из заготовки исправляет базу.
    MigrationStep step{2, "add_weight", {}};
    step.operations.emplace_back(AddColumn{
        "trade_product", platform::storage::fieldColumn({"weight", FieldType::decimal(10, 3)})});
    migrations.at(1).steps.push_back(step);
    auto fixed = manager(migrations, second);
    EXPECT_EQ(fixed.updateAll().at(0).state, InfobaseState::Ready);
    EXPECT_EQ(fixed.draftMigrations(), "");
}

TEST_F(InfobaseTest, DraftsFirstStepsWithoutInfobases) {
    const auto schema = productSchema({{"title", FieldType::string(50)}});
    const std::string draft = manager({}, schema).draftMigrations();
    EXPECT_NE(draft.find("recordTable(\"platform_user\""), std::string::npos);
    EXPECT_NE(draft.find("recordTable(\"trade_product\""), std::string::npos);
}
