#include "InstalledModules.hpp"

#include "CommandLine.hpp"
#include "InfobaseManager.hpp"
#include "InfobaseTest.hpp"
#include <platform/storage/Reorganization.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using platform::kernel::BuiltinUser;
using platform::kernel::builtinUsers;
using platform::kernel::kSystemUserId;
using platform::server::Configuration;
using platform::server::InfobaseManager;
using platform::server::installedModules;
using platform::server::runCommand;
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

    const std::vector<RenameHint> releasedHints = {
        {"trade_receipt__lines", "price", "purchase_price"},
    };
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

// Демо-данные сохраняются обычным сохранением: с версиями и журналом от двух пользователей.
TEST_F(InfobaseTest, DemoDataHasHistoryAndIsAddedOnce) {
    manager(installedModules()).create(name_);
    const auto addDemoData = [this] {
        std::ostringstream output;
        std::ostringstream errors;
        InfobaseManager infobases = manager(installedModules());
        EXPECT_EQ(runCommand({"add-demo-data", name_}, infobases, output, errors), 0)
            << errors.str();
        return output.str();
    };

    EXPECT_EQ(addDemoData(), name_ + ": готова\n" + name_ +
                                 ": добавлены демо-данные, сохранений: 9\n"
                                 "    trade_unit: 3\n    trade_warehouse: 2\n    trade_product: 5\n"
                                 "    trade_receipt: 3\n");
    EXPECT_EQ(query(name_, "SELECT count(*) FROM trade_receipt__lines"), "6");
    EXPECT_EQ(query(name_, "SELECT string_agg(version || ' ' || deleted, ', ' ORDER BY id) "
                           "FROM trade_receipt"),
              "3 false, 1 false, 2 true");
    EXPECT_EQ(query(name_, "SELECT count(DISTINCT changed_by) FROM platform_change "
                           "WHERE record = 'trade_receipt' AND version > 1"),
              "2");
    // Цена удалённой строки и новая цена болта.
    EXPECT_EQ(query(name_, "SELECT count(*) FROM platform_change_value "
                           "WHERE table_name = 'trade_receipt__lines' "
                           "AND column_name = 'purchase_price'"),
              "2");

    EXPECT_EQ(addDemoData(), name_ + ": готова\n" + name_ + ": демо-данные уже есть\n");
    EXPECT_EQ(query(name_, "SELECT count(*) FROM trade_product"), "5");
}
