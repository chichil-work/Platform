#include "InstalledModules.hpp"

#include "InfobaseManager.hpp"
#include "InfobaseTest.hpp"
#include <platform/storage/ApplyMigrations.hpp>

#include <gtest/gtest.h>

#include <map>
#include <string>

using platform::kernel::BuiltinUser;
using platform::kernel::builtinUsers;
using platform::kernel::kSystemUserId;
using platform::server::catalogMigrations;
using platform::server::Configuration;
using platform::server::installedModules;
using platform::server::test::InfobaseTest;
using platform::storage::DatabaseEngine;
using platform::storage::stepChecksums;

// Суммы хранятся в каждой базе. Если сумма выпущенного шага изменилась, верните шаг, а не правьте
// число: иначе существующие базы не откроются. Новый шаг добавляет сюда новую строку.
TEST(InstalledModules, ReleasedStepsNeverChange) {
    using Checksums = std::map<std::string, std::string>;
    EXPECT_EQ(stepChecksums(catalogMigrations(), DatabaseEngine::PostgreSql),
              (Checksums{{"catalog/0001", "2cefdd10537ceabb"}}));
    EXPECT_EQ(stepChecksums(installedModules().migrations, DatabaseEngine::PostgreSql),
              (Checksums{{"platform/0001", "ff53688580f733eb"},
                         {"platform/0002", "a4ab0367de672af0"},
                         {"trade/0001", "97deb74c3ed59105"}}));
}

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
