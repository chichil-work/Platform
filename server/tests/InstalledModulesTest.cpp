#include "InstalledModules.hpp"

#include "CommandLine.hpp"
#include "InfobaseManager.hpp"
#include "InfobaseTest.hpp"
#include <platform/kernel/Module.hpp>
#include <platform/storage/Reorganization.hpp>
#include <platform/storage/ServerModule.hpp>
#include <platform/storage/StorageError.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using platform::kernel::BuiltinUser;
using platform::kernel::builtinUsers;
using platform::kernel::kAdministratorUserId;
using platform::kernel::kInfobaseAdministratorRoleId;
using platform::kernel::kSystemUserId;
using platform::server::InfobaseManager;
using platform::server::installedModules;
using platform::server::orderByDependencies;
using platform::server::runCommand;
using platform::server::test::InfobaseTest;
using platform::storage::ColumnDefinition;
using platform::storage::ColumnKind;
using platform::storage::ColumnType;
using platform::storage::RenameHint;
using platform::storage::ServerModule;
using platform::storage::StorageError;
using platform::storage::TableDefinition;

namespace {

ColumnDefinition required(std::string name, ColumnType type) {
    ColumnDefinition column{std::move(name), type};
    column.notNull = true;
    return column;
}

// Модуль без Record: для порядка модулей важны только имя и зависимости.
class FakeModule final : public ServerModule, public platform::kernel::Module {
public:
    FakeModule(std::string name, std::vector<std::string> dependencies)
        : descriptor_{std::move(name), std::move(dependencies)} {}

    platform::kernel::ModuleDescriptor descriptor() const override { return descriptor_; }
    std::vector<platform::kernel::RecordDescriptor> records() const override { return {}; }
    const platform::kernel::Module& shared() const override { return *this; }
    platform::storage::ModuleUpdates updates() const override { return {descriptor_.name, 1, {}}; }

private:
    platform::kernel::ModuleDescriptor descriptor_;
};

std::string namesOf(const std::vector<const ServerModule*>& modules) {
    std::string names;
    for (const ServerModule* module : modules) {
        names += (names.empty() ? "" : " ") + module->shared().descriptor().name;
    }
    return names;
}

} // namespace

// Список модулей собирает CMake в любом порядке, зависимости сервер ставит раньше сам (D-058).
TEST(InstalledModules, OrdersModulesByDependencies) {
    const FakeModule acme("acme", {"trade", "platform"});
    const FakeModule trade("trade", {"platform"});
    const FakeModule platformModule("platform", {});
    const FakeModule reports("reports", {"platform"});
    EXPECT_EQ(namesOf(orderByDependencies({&acme, &trade, &platformModule, &reports})),
              "platform trade acme reports");

    const FakeModule lonely("lonely", {"missing"});
    EXPECT_THROW(orderByDependencies({&platformModule, &lonely}), StorageError);
    const FakeModule first("first", {"second"});
    const FakeModule second("second", {"first"});
    EXPECT_THROW(orderByDependencies({&platformModule, &first, &second}), StorageError);
}

// Базу, которую реорганизовала новая сборка, должна открыть и старая (D-049). Поэтому выпущенные
// колонки служебных таблиц и прежние имена не меняются и не удаляются: новые добавляются сюда.
TEST(InstalledModules, ReleasedFormatStays) {
    const ColumnType name{ColumnKind::String, 0, 0, 63};
    const ColumnType moment{ColumnKind::DateTime};
    ColumnDefinition module = required("module", name);
    module.primaryKey = true;
    ColumnDefinition userId = required("user_id", {ColumnKind::Uuid});
    userId.primaryKey = true;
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
        {"platform__password",
         {userId, required("hash", {ColumnKind::String, 0, 0, 200}),
          required("updated_at", moment)}},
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

// В новой базе только встроенные пользователи. Демо-данные сохраняются обычным сохранением:
// с версиями и журналом от двух пользователей.
TEST_F(InfobaseTest, NewInfobaseHasUsersAndDemoDataOnce) {
    manager(installedModules()).create(name_);
    EXPECT_EQ(query(name_, "SELECT count(*) FROM platform_user"), "3");
    for (const BuiltinUser& user : builtinUsers()) {
        const std::string condition = " FROM platform_user WHERE id = '" + user.id.toString() + "'";
        EXPECT_EQ(query(name_, "SELECT name" + condition), user.name);
        EXPECT_EQ(query(name_, "SELECT login" + condition), user.login);
        EXPECT_EQ(query(name_, "SELECT created_by" + condition), kSystemUserId.toString());
        EXPECT_EQ(query(name_, "SELECT updated_by" + condition), kSystemUserId.toString());
        // Администратору Система потом выдала роль «Администратор информационной базы».
        EXPECT_EQ(query(name_, "SELECT version" + condition),
                  user.id == kAdministratorUserId ? "2" : "1");
    }
    EXPECT_EQ(query(name_, "SELECT name FROM platform_role"), "Администратор информационной базы");
    EXPECT_EQ(query(name_, "SELECT role::text FROM platform_user__roles WHERE record_id = '" +
                               kAdministratorUserId.toString() + "'"),
              kInfobaseAdministratorRoleId.toString());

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
