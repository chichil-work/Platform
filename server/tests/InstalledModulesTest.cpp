#include "InstalledModules.hpp"

#include "CommandLine.hpp"
#include "InfobaseManager.hpp"
#include "InfobaseTest.hpp"
#include "SampleModules.hpp"
#include "TestFolder.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/storage/Reorganization.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using platform::client::test::TestFolder;
using platform::kernel::BuiltinUser;
using platform::kernel::builtinUsers;
using platform::kernel::kAdministratorUserId;
using platform::kernel::kInfobaseAdministratorRoleId;
using platform::kernel::kSystemUserId;
using platform::server::checkModules;
using platform::server::configurationOf;
using platform::server::InfobaseManager;
using platform::server::InstalledModules;
using platform::server::loadInstalledModules;
using platform::server::printModuleProblems;
using platform::server::runCommand;
using platform::server::test::InfobaseTest;
using platform::server::test::sampleModules;
using platform::storage::ColumnDefinition;
using platform::storage::ColumnKind;
using platform::storage::ColumnType;
using platform::storage::TableDefinition;

namespace {

ColumnDefinition required(std::string name, ColumnType type) {
    ColumnDefinition column{std::move(name), type};
    column.notNull = true;
    return column;
}

} // namespace

// Базу, которую реорганизовала новая сборка, должна открыть и старая (D-049). Поэтому выпущенные
// колонки служебных таблиц не меняются и не удаляются: новые добавляются сюда.
TEST(InstalledModules, ReleasedFormatStays) {
    const ColumnType name{ColumnKind::String, 0, 0, 63};
    const ColumnType moment{ColumnKind::DateTime};
    ColumnDefinition module = required("module", name);
    module.primaryKey = true;
    ColumnDefinition userId = required("user_id", {ColumnKind::Uuid});
    userId.primaryKey = true;
    ColumnDefinition rowId = required("id", {ColumnKind::Uuid});
    rowId.primaryKey = true;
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
        {"platform__draft_key",
         {userId, required("key", {ColumnKind::String, 0, 0, 64}), required("created_at", moment)}},
        {"platform__open_form",
         {rowId,
          required("user_id", {ColumnKind::Uuid}),
          required("kind", {ColumnKind::String, 0, 0, 20}),
          required("record", name),
          {"record_id", {ColumnKind::Uuid}}}},
        {"platform__postponed",
         {rowId, required("user_id", {ColumnKind::Uuid}), required("record", name),
          required("record_id", {ColumnKind::Uuid}), required("postponed_at", moment),
          required("content", {ColumnKind::Text})}},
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
}

// В новой базе только встроенные пользователи. Демо-данные сохраняются обычным сохранением:
// с версиями и журналом от двух пользователей.
TEST_F(InfobaseTest, NewInfobaseHasUsersAndDemoDataOnce) {
    manager(configurationOf(sampleModules().modules)).create(name_);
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
        InfobaseManager infobases = manager(configurationOf(sampleModules().modules));
        EXPECT_EQ(runCommand({"add-demo-data", name_}, infobases, output, errors), 0)
            << errors.str();
        return output.str();
    };

    EXPECT_EQ(addDemoData(), name_ + ": готова\n" + name_ +
                                 ": добавлены демо-данные, сохранений: 3\n"
                                 "    sample_unit: 1\n    sample_product: 1\n");
    EXPECT_EQ(query(name_, "SELECT version || ' ' || title FROM sample_product"), "2 Болт М8");
    EXPECT_EQ(query(name_, "SELECT count(DISTINCT changed_by) FROM platform_change "
                           "WHERE record = 'sample_product'"),
              "2");

    EXPECT_EQ(addDemoData(), name_ + ": готова\n" + name_ + ": демо-данные уже есть\n");
    EXPECT_EQ(query(name_, "SELECT count(*) FROM sample_product"), "1");
}

// Негодный модуль не мешает остальным. Без каталога сервер работает с одним модулем platform.
TEST(InstalledModules, BrokenModuleIsLeftOut) {
    const TestFolder folder;
    const std::filesystem::path sample = std::filesystem::path(PLATFORM_TEST_MODULES) / "sample";
    std::filesystem::copy(sample, folder.path() / "sample");
    // Паспорт на месте, а библиотеку заменили.
    std::filesystem::copy(sample, folder.path() / "broken");
    for (const auto& entry : std::filesystem::directory_iterator(folder.path() / "broken")) {
        if (entry.path().extension() == ".so") {
            std::ofstream(entry.path()) << "не библиотека";
        }
    }
    const InstalledModules installed = loadInstalledModules(folder.path());
    EXPECT_NE(configurationOf(installed.modules).schema.find("sample_product"), nullptr);
    EXPECT_EQ(installed.modules.size(), 2U);
    std::ostringstream output;
    EXPECT_EQ(checkModules(installed, output), 1);
    EXPECT_NE(output.str().find("sample 1.2.0: годен\nbroken 1.2.0: не загружен\n"),
              std::string::npos)
        << output.str();
    EXPECT_NE(output.str().find("повреждён или заменён"), std::string::npos) << output.str();
    std::ostringstream usable;
    EXPECT_EQ(checkModules(sampleModules(), usable), 0) << usable.str();

    const InstalledModules none = loadInstalledModules(folder.path() / "nothing");
    EXPECT_EQ(none.modules.size(), 1U);
    std::ostringstream problems;
    printModuleProblems(none, problems);
    EXPECT_NE(problems.str().find("Каталог модулей"), std::string::npos) << problems.str();
}
