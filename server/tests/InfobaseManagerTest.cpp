#include "InfobaseTest.hpp"
#include <platform/storage/StorageError.hpp>

#include <gtest/gtest.h>

#include <string>

using platform::server::DataLossPolicy;
using platform::server::test::InfobaseTest;
using platform::storage::DatabaseEngine;
using platform::storage::sqlHandler;
using platform::storage::StorageError;

// Неверное имя, повторное, неизвестное, занятое чужой базой СУБД и неизвестный язык.
TEST_F(InfobaseTest, RejectsWrongNamesAndForeignDatabase) {
    auto infobases = manager();
    EXPECT_THROW(infobases.update(name_, DataLossPolicy::Ask), StorageError);
    infobases.create(name_);
    EXPECT_THROW(infobases.create(name_), StorageError);
    for (const std::string& name :
         {std::string(), std::string("Trade"), std::string("склад"), std::string("a b"),
          std::string("a'b"), std::string("a__b"), std::string(55, 'a')}) {
        EXPECT_THROW(infobases.create(name), StorageError) << name;
    }
    for (const std::string& locale : {std::string("xx-nonsense"), std::string("ru'RU")}) {
        EXPECT_THROW(infobases.create(name_ + "c", locale), StorageError) << locale;
    }
    EXPECT_FALSE(server()->databaseExists("infobase_" + name_ + "c"));
    EXPECT_EQ(infobases.list().size(), 1U);

    const std::string foreign = name_ + "b";
    server()->createDatabase("infobase_" + foreign);
    EXPECT_THROW(infobases.create(foreign), StorageError);
    EXPECT_TRUE(server()->databaseExists("infobase_" + foreign));
    server()->dropDatabase("infobase_" + foreign);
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
