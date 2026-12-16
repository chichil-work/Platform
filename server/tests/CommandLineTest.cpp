#include "CommandLine.hpp"

#include "InfobaseTest.hpp"

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <utility>
#include <vector>

using platform::kernel::FieldType;
using platform::server::InfobaseManager;
using platform::server::runCommand;
using platform::server::test::InfobaseTest;
using platform::storage::DatabaseEngine;
using platform::storage::DatabaseServer;
using platform::storage::DropColumn;

namespace {

struct Result {
    int code = 0;
    std::string output;
    std::string errors;
};

Result run(const std::vector<std::string>& arguments, InfobaseManager manager) {
    std::ostringstream output;
    std::ostringstream errors;
    const int code = runCommand(arguments, manager, output, errors);
    return {code, output.str(), errors.str()};
}

// Для команд, которые не должны обращаться к базе.
InfobaseManager unavailable() {
    return InfobaseManager(DatabaseServer::create(DatabaseEngine::PostgreSql, "host=/nonexistent"),
                           {platform::kernel::SchemaBuilder().build(), {}});
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

} // namespace

TEST(CommandLine, PrintsHelpWithoutDatabase) {
    const Result result = run({"help"}, unavailable());
    EXPECT_EQ(result.code, 0);
    EXPECT_TRUE(contains(result.output, "create-infobase"));
}

TEST(CommandLine, RejectsWrongCommands) {
    const std::vector<std::vector<std::string>> wrong = {
        {"unknown"},
        {"create-infobase"},
        {"create-infobase", "a", "b"},
        {"update-infobase", "a", "--force"},
    };
    for (const auto& arguments : wrong) {
        const Result result = run(arguments, unavailable());
        EXPECT_EQ(result.code, 1) << arguments[0];
        EXPECT_TRUE(contains(result.errors, "Неверная команда")) << arguments[0];
    }
}

TEST(CommandLine, ReportsUnavailableDatabase) {
    const Result result = run({}, unavailable());
    EXPECT_EQ(result.code, 1);
    EXPECT_FALSE(result.errors.empty());
}

TEST_F(InfobaseTest, CommandsCreateAndListInfobases) {
    EXPECT_TRUE(contains(run({}, manager({})).output, "Информационных баз нет"));
    EXPECT_EQ(run({"create-infobase", name_}, manager({})).code, 0);
    EXPECT_EQ(run({"list-infobases"}, manager({})).output, name_ + "\n");
    EXPECT_EQ(run({}, manager({})).output, name_ + ": готова\n");
    EXPECT_EQ(run({"create-infobase", name_}, manager({})).code, 1);
}

TEST_F(InfobaseTest, StartWarnsAboutDataLossAndWaits) {
    manager(firstVersion()).create(name_);
    const auto dropPrice = withStep("drop_price", DropColumn{"trade_product", "price"});

    const Result started = run({}, manager(dropPrice));
    EXPECT_EQ(started.code, 0);
    EXPECT_TRUE(contains(started.output, "колонка price, заполнено значений: 1")) << started.output;
    const std::string confirmation = "update-infobase " + name_ + " --allow-data-loss";
    EXPECT_TRUE(contains(started.output, confirmation)) << started.output;

    EXPECT_EQ(run({"update-infobase", name_}, manager(dropPrice)).code, 1);
    EXPECT_EQ(query(name_, "SELECT price FROM trade_product"), "12.50");

    const Result confirmed =
        run({"update-infobase", name_, "--allow-data-loss"}, manager(dropPrice));
    EXPECT_EQ(confirmed.code, 0);
    EXPECT_TRUE(contains(confirmed.output, "Удалены данные")) << confirmed.output;
}

TEST_F(InfobaseTest, CommandsShowDifferencesAndDraft) {
    const auto first = productSchema({{"title", FieldType::string(50)}});
    const auto second =
        productSchema({{"title", FieldType::string(50)}, {"note", FieldType::text()}});
    const auto migrations = createTablesOf(first);
    manager(migrations, first).create(name_);

    const Result started = run({}, manager(migrations, second));
    EXPECT_EQ(started.code, 0);
    EXPECT_TRUE(contains(started.output, "нет колонки trade_product.note")) << started.output;
    EXPECT_TRUE(contains(started.output, "platform_server draft-migration")) << started.output;
    EXPECT_EQ(run({"update-infobase", name_}, manager(migrations, second)).code, 1);

    const Result draft = run({"draft-migration"}, manager(migrations, second));
    EXPECT_EQ(draft.code, 0);
    EXPECT_TRUE(contains(draft.output, "AddColumn{\"trade_product\"")) << draft.output;
    EXPECT_TRUE(contains(run({"draft-migration"}, manager(migrations, first)).output,
                         "новый шаг не нужен"));
}
