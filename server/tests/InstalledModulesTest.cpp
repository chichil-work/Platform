#include "InstalledModules.hpp"

#include "InfobaseTest.hpp"

#include <gtest/gtest.h>

#include <string>

using platform::kernel::BuiltinUser;
using platform::kernel::builtinUsers;
using platform::kernel::kSystemUserId;
using platform::server::Configuration;
using platform::server::installedModules;
using platform::server::test::InfobaseTest;

// Забытый шаг миграции любого модуля заметен здесь, а не при запуске сервера.
TEST_F(InfobaseTest, InstalledModulesHaveAllMigrationSteps) {
    const Configuration modules = installedModules();
    EXPECT_EQ(manager(modules.migrations, modules.schema).draftMigrations(), "");
}

TEST_F(InfobaseTest, NewInfobaseHasBuiltinUsers) {
    const Configuration modules = installedModules();
    manager(modules.migrations, modules.schema).create(name_);

    EXPECT_EQ(query(name_, "SELECT count(*) FROM platform_user"), "3");
    for (const BuiltinUser& user : builtinUsers()) {
        const std::string condition = " FROM platform_user WHERE id = '" + user.id.toString() + "'";
        EXPECT_EQ(query(name_, "SELECT name" + condition), user.name);
        EXPECT_EQ(query(name_, "SELECT created_by" + condition), kSystemUserId.toString());
        EXPECT_EQ(query(name_, "SELECT updated_by" + condition), kSystemUserId.toString());
        EXPECT_EQ(query(name_, "SELECT version" + condition), "1");
    }
}
