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
        {"purge-deleted", "a", "--force"},
        {"deleted-columns"},
        {"move-column", "a", "t", "c"},
        {"move-column", "a", "t", "c", "f", "--force"},
        {"move-column", "a", "t", "c", "f", "--overwrite", "--overwrite"},
        {"add-demo-data"},
        {"add-demo-data", "a", "b"},
        {"draft-migration"},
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
    EXPECT_TRUE(contains(run({}, manager()).output, "Информационных баз нет"));
    EXPECT_EQ(run({"create-infobase", name_}, manager()).code, 0);
    EXPECT_EQ(run({"list-infobases"}, manager()).output, name_ + "\n");
    EXPECT_EQ(run({}, manager()).output, name_ + ": готова\n");
    EXPECT_EQ(run({"create-infobase", name_}, manager()).code, 1);
}

// Смена типа: "12.50" в строку из трёх символов не помещается.
TEST_F(InfobaseTest, StartWarnsAboutDataLossAndWaits) {
    manager(firstVersion()).create(name_);
    addBolt(name_);
    const auto shortPrice =
        productSchema({{"title", FieldType::text()}, {"price", FieldType::string(3)}});

    const Result started = run({}, manager(shortPrice));
    EXPECT_EQ(started.code, 0);
    EXPECT_TRUE(contains(started.output, "trade_product.price: значений: 1, прежние в "
                                         "trade_product.price__deleted"))
        << started.output;
    const std::string confirmation = "update-infobase " + name_ + " --allow-data-loss";
    EXPECT_TRUE(contains(started.output, confirmation)) << started.output;

    EXPECT_EQ(run({"update-infobase", name_}, manager(shortPrice)).code, 1);
    EXPECT_EQ(query(name_, "SELECT price FROM trade_product"), "12.50");

    const Result confirmed =
        run({"update-infobase", name_, "--allow-data-loss"}, manager(shortPrice));
    EXPECT_EQ(confirmed.code, 0);
    EXPECT_TRUE(contains(confirmed.output, "Изменены значения")) << confirmed.output;
    // Число, которое в строку не помещается, не обрезается: колонка пустеет, прежнее - в копии.
    EXPECT_EQ(query(name_, "SELECT coalesce(price, '-') || ' ' || price__deleted "
                           "FROM trade_product"),
              "- 12.50");
    EXPECT_TRUE(contains(run({}, manager(shortPrice)).output, name_ + ": готова"));
}

TEST_F(InfobaseTest, PurgeDeletedAsksThenDeletes) {
    manager(firstVersion()).create(name_);
    addBolt(name_);
    const auto noPrice = productSchema({{"title", FieldType::text()}});
    EXPECT_EQ(run({"purge-deleted", name_}, manager(noPrice)).output,
              name_ + ": удалённых данных нет\n");
    EXPECT_EQ(run({}, manager(noPrice)).code, 0);

    const Result asked = run({"purge-deleted", name_}, manager(noPrice));
    EXPECT_EQ(asked.code, 0);
    EXPECT_TRUE(contains(asked.output, "колонка trade_product.price__deleted (было price)"))
        << asked.output;
    EXPECT_TRUE(contains(asked.output, "purge-deleted " + name_ + " --allow-data-loss"))
        << asked.output;
    EXPECT_EQ(query(name_, "SELECT price__deleted FROM trade_product"), "12.50");

    const Result purged = run({"purge-deleted", name_, "--allow-data-loss"}, manager(noPrice));
    EXPECT_EQ(purged.code, 0);
    EXPECT_TRUE(contains(purged.output, "удалено окончательно")) << purged.output;
    EXPECT_EQ(query(name_, "SELECT count(*) FROM information_schema.columns "
                           "WHERE table_name = 'trade_product' AND column_name LIKE 'price%'"),
              "0");
}

TEST_F(InfobaseTest, MoveColumnAsksSavesAndOverwrites) {
    manager(firstVersion()).create(name_);
    addBolt(name_);
    const auto cost =
        productSchema({{"title", FieldType::text()}, {"cost", FieldType::decimal(15, 2)}});
    EXPECT_EQ(run({}, manager(cost)).code, 0);

    const Result listed = run({"deleted-columns", name_}, manager(cost));
    EXPECT_EQ(listed.code, 0);
    EXPECT_TRUE(contains(listed.output, "trade_product.price__deleted (было price), значений: 1"))
        << listed.output;
    EXPECT_TRUE(contains(listed.output, "cost: пусто")) << listed.output;
    const std::vector<std::string> move = {"move-column", name_, "trade_product", "price__deleted",
                                           "cost"};
    EXPECT_TRUE(contains(listed.output, "move-column " + name_ +
                                            " trade_product price__deleted "
                                            "cost"))
        << listed.output;

    const Result asked = run(move, manager(cost));
    EXPECT_EQ(asked.code, 0);
    EXPECT_TRUE(contains(asked.output, "перенесутся как есть: 1")) << asked.output;
    EXPECT_EQ(query(name_, "SELECT cost FROM trade_product"), "NULL");

    std::vector<std::string> confirmed = move;
    confirmed.emplace_back("--allow-data-loss");
    const Result moved = run(confirmed, manager(cost));
    EXPECT_EQ(moved.code, 0);
    EXPECT_TRUE(contains(moved.output, "перенесено значений: 1, изменено записей: 1"))
        << moved.output;
    EXPECT_EQ(query(name_, "SELECT cost || ' ' || version FROM trade_product"), "12.50 2");
    EXPECT_EQ(query(name_, "SELECT count(*) FROM platform_change_value WHERE column_name = 'cost'"),
              "1");

    const Result again = run(move, manager(cost));
    EXPECT_TRUE(contains(again.output, "поле уже заполнено, не трогается: 1")) << again.output;
    EXPECT_TRUE(contains(again.output, "Переносить нечего")) << again.output;

    execute(name_, "UPDATE trade_product SET cost = 99");
    std::vector<std::string> overwrite = move;
    overwrite.emplace_back("--overwrite");
    const Result overwriteAsked = run(overwrite, manager(cost));
    EXPECT_TRUE(contains(overwriteAsked.output, "из них перезапишут заполненное поле: 1"))
        << overwriteAsked.output;
    overwrite.emplace_back("--allow-data-loss");
    EXPECT_EQ(run(overwrite, manager(cost)).code, 0);
    EXPECT_EQ(query(name_, "SELECT cost || ' ' || version FROM trade_product"), "12.50 3");
}

TEST_F(InfobaseTest, StartPrintsWhatChanged) {
    manager(firstVersion()).create(name_);
    const auto second = productSchema({{"title", FieldType::text()},
                                       {"price", FieldType::decimal(15, 2)},
                                       {"note", FieldType::text()}});

    const Result started = run({}, manager(second));
    EXPECT_EQ(started.code, 0);
    EXPECT_EQ(started.output, name_ + ": готова\n    добавлена колонка trade_product.note\n");
    EXPECT_EQ(run({"update-infobase", name_}, manager(second)).output, name_ + ": готова\n");
}
