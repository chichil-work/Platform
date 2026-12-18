#include "InstalledModules.hpp"

#include "InfobaseManager.hpp"
#include "InfobaseTest.hpp"
#include <platform/storage/Reorganization.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using platform::kernel::BuiltinUser;
using platform::kernel::builtinUsers;
using platform::kernel::kSystemUserId;
using platform::server::Configuration;
using platform::server::installedModules;
using platform::server::test::InfobaseTest;
using platform::storage::ColumnDefinition;
using platform::storage::ColumnKind;
using platform::storage::ColumnType;
using platform::storage::RenameHint;
using platform::storage::TableDefinition;

namespace {

ColumnDefinition required(std::string name, ColumnType type) {
    ColumnDefinition column{std::move(name), type};
    column.notNull = true;
    return column;
}

} // namespace

// Базу, которую реорганизовала новая сборка, должна открыть и старая (D-049). Поэтому выпущенные
// колонки служебных таблиц и прежние имена не меняются и не удаляются: новые добавляются сюда.
TEST(InstalledModules, ReleasedFormatStays) {
    const ColumnType name{ColumnKind::String, 0, 0, 63};
    const ColumnType moment{ColumnKind::DateTime};
    ColumnDefinition module = required("module", name);
    module.primaryKey = true;
    const std::vector<TableDefinition> released = {
        {"platform__module",
         {module, required("version", {ColumnKind::Integer}), required("updated_at", moment)}},
        {"platform__rename",
         {required("scope", name), required("old_name", name), required("new_name", name),
          required("recorded_at", moment)}},
        {"platform__deleted",
         {required("table_name", name), required("column_name", name),
          required("original_name", name), required("reason", {ColumnKind::String, 0, 0, 20}),
          required("deleted_at", moment)}},
    };
    const std::vector<TableDefinition> tables = platform::storage::reorganizationTables();
    for (const TableDefinition& table : released) {
        const auto current =
            std::find_if(tables.begin(), tables.end(),
                         [&table](const TableDefinition& item) { return item.name == table.name; });
        ASSERT_NE(current, tables.end()) << table.name;
        for (const ColumnDefinition& column : table.columns) {
            EXPECT_NE(std::find(current->columns.begin(), current->columns.end(), column),
                      current->columns.end())
                << table.name << "." << column.name;
        }
    }

    const std::vector<RenameHint> releasedHints = {};
    const std::vector<RenameHint> hints = platform::storage::renameHints(installedModules().schema);
    for (const RenameHint& hint : releasedHints) {
        EXPECT_NE(std::find(hints.begin(), hints.end(), hint), hints.end())
            << hint.scope << " " << hint.oldName << " -> " << hint.newName;
    }
}

TEST_F(InfobaseTest, NewInfobaseHasBuiltinUsers) {
    Configuration modules = installedModules();
    manager(std::move(modules.schema), std::move(modules.modules)).create(name_);

    EXPECT_EQ(query(name_, "SELECT count(*) FROM platform_user"), "3");
    for (const BuiltinUser& user : builtinUsers()) {
        const std::string condition = " FROM platform_user WHERE id = '" + user.id.toString() + "'";
        EXPECT_EQ(query(name_, "SELECT name" + condition), user.name);
        EXPECT_EQ(query(name_, "SELECT created_by" + condition), kSystemUserId.toString());
        EXPECT_EQ(query(name_, "SELECT updated_by" + condition), kSystemUserId.toString());
        EXPECT_EQ(query(name_, "SELECT version" + condition), "1");
    }
}
