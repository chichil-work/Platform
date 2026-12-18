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
using platform::storage::DatabaseEngine;
using platform::storage::sqlHandler;
using platform::storage::StorageError;

TEST_F(InfobaseTest, CreatesSeveralInfobasesWithTables) {
    const std::string second = name_ + "b";
    manager(firstVersion()).create(second);
    manager(firstVersion()).create(name_);

    const std::vector<Infobase> infobases = manager().list();
    ASSERT_EQ(infobases.size(), 2U);
    EXPECT_EQ(infobases[0].name, name_);
    EXPECT_EQ(infobases[1].name, second);
    EXPECT_EQ(query(name_, "SELECT count(*) FROM trade_product"), "0");
    EXPECT_EQ(query(second, "SELECT count(*) FROM trade_product"), "0");
}

TEST_F(InfobaseTest, RejectsDuplicateAndInvalidNames) {
    auto infobases = manager();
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
    const Updates broken = {
        {"trade", 1, {sqlHandler(1, "broken", {{DatabaseEngine::PostgreSql, "SELECT nothing"}})}}};
    EXPECT_THROW(manager(firstVersion(), broken).create(name_), StorageError);
    EXPECT_FALSE(server()->databaseExists("infobase_" + name_));
    EXPECT_TRUE(manager().list().empty());
    // Имя осталось свободным.
    EXPECT_NO_THROW(manager(firstVersion()).create(name_));
}

TEST_F(InfobaseTest, DoesNotTouchUnknownDatabase) {
    const std::string database = "infobase_" + name_;
    server()->createDatabase(database);
    EXPECT_THROW(manager().create(name_), StorageError);
    EXPECT_TRUE(server()->databaseExists(database));
    server()->dropDatabase(database);
}

TEST_F(InfobaseTest, UpdatesTablesOnStart) {
    manager(firstVersion()).create(name_);
    addBolt(name_);
    auto updated = manager(productSchema({
        {"title", FieldType::text()},
        {.name = "cost", .type = FieldType::decimal(15, 2), .previousNames = {"price"}},
    }));

    const std::vector<InfobaseStatus> statuses = updated.updateAll();
    ASSERT_EQ(statuses.size(), 1U);
    EXPECT_EQ(statuses[0].state, InfobaseState::Ready);
    EXPECT_EQ(statuses[0].report.actions,
              std::vector<std::string>{"колонка trade_product.price переименована в cost"});
    EXPECT_EQ(query(name_, "SELECT cost FROM trade_product"), "12.50");

    EXPECT_TRUE(updated.updateAll().at(0).report.actions.empty());
}

// Смена типа: "12.50" в строку из трёх символов не помещается.
TEST_F(InfobaseTest, DataLossNeedsConfirmation) {
    manager(firstVersion()).create(name_);
    addBolt(name_);
    auto updated =
        manager(productSchema({{"title", FieldType::text()}, {"price", FieldType::string(3)}}));

    const InfobaseStatus asked = updated.updateAll().at(0);
    EXPECT_EQ(asked.state, InfobaseState::NeedsConfirmation);
    EXPECT_EQ(asked.report.losses, (std::vector<platform::storage::DataLoss>{
                                       {"trade_product", "price", 1, "price__deleted"}}));
    EXPECT_EQ(query(name_, "SELECT price FROM trade_product"), "12.50");

    EXPECT_EQ(updated.update(name_, DataLossPolicy::Allow).state, InfobaseState::Ready);
    // Число, которое в строку не помещается, не обрезается: колонка пустеет, прежнее - в копии.
    EXPECT_EQ(query(name_, "SELECT coalesce(price, '-') || ' ' || price__deleted "
                           "FROM trade_product"),
              "- 12.50");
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
    EXPECT_THROW(manager().update(name_, DataLossPolicy::Ask), StorageError);
}
