#include "TestDatabase.hpp"
#include "TestSchema.hpp"
#include <platform/storage/Reorganization.hpp>
#include <platform/storage/StorageError.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace platform::storage;
using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::kernel::RecordDescriptor;
using platform::kernel::Schema;
using platform::kernel::SchemaBuilder;
using platform::storage::test::DatabaseTest;
using platform::storage::test::makeTestSchema;
using platform::storage::test::TemporaryDatabase;

namespace {

using Lines = std::vector<std::string>;

constexpr const char* kSystem = "'00000000-0000-8000-8000-000000000003'";
constexpr const char* kGoods = "'00000000-0000-7000-8000-000000000001'";
constexpr const char* kUnit = "'00000000-0000-7000-8000-000000000002'";
constexpr const char* kChange = "'00000000-0000-7000-8000-000000000003'";

// Модуль platform и Record модуля trade.
Schema schemaOf(std::vector<RecordDescriptor> records) {
    SchemaBuilder builder;
    platform::kernel::addPlatformModule(builder);
    builder.addModule({"trade", {"platform"}});
    for (RecordDescriptor& record : records) {
        builder.addRecord("trade", std::move(record));
    }
    return std::move(builder).build();
}

bool contains(const Lines& lines, const std::string& line) {
    return std::find(lines.begin(), lines.end(), line) != lines.end();
}

class ReorganizationTest : public DatabaseTest {
protected:
    void SetUp() override {
        DatabaseTest::SetUp();
        if (!IsSkipped()) {
            database_.emplace(server());
            connection_ = database_->connect();
        }
    }

    // Реорганизация в своей транзакции. Без ошибок - фиксируется.
    ReorganizationReport reorganizeTo(const Target& target) {
        const auto transaction = connection_->begin();
        ReorganizationReport report = reorganize(*transaction, connection_->dialect(), target);
        transaction->commit();
        return report;
    }

    void execute(const std::string& sql) { connection_->execute({sql}); }

    // Первое значение первой строки.
    std::string value(const std::string& sql) {
        return connection_->begin()->query(sql).at(0).at(0).value_or("NULL");
    }

    // Строка Record от имени Системы. Первой должна быть сама Система в platform_user.
    void insertRecord(const std::string& table, const std::string& id, const std::string& columns,
                      const std::string& values) {
        execute("INSERT INTO " + table +
                " (id, version, deleted, created_by, created_at, updated_by, updated_at, " +
                columns + ") VALUES (" + id + ", 1, false, " + kSystem + ", now(), " + kSystem +
                ", now(), " + values + ")");
    }

    // Запись журнала изменений об одном поле.
    void insertChange(const std::string& record, const std::string& column) {
        execute(std::string("INSERT INTO platform_change VALUES (") + kChange + ", '" + record +
                "', " + kGoods + ", 1, " + kChange + ", " + kSystem + ", now())");
        execute(std::string("INSERT INTO platform_change_value VALUES (") + kChange + ", '" +
                record + "', NULL, '" + column + "', NULL, '1')");
    }

    void insertSystem() { insertRecord("platform_user", kSystem, "name", "'Система'"); }

private:
    std::optional<TemporaryDatabase> database_;
    std::unique_ptr<Connection> connection_;
};

} // namespace

TEST_F(ReorganizationTest, CreatesTablesOnceAndDropsStepJournal) {
    execute("CREATE TABLE platform__migration (id TEXT)");
    const Target target = targetOf(makeTestSchema(), {});

    const ReorganizationReport created = reorganizeTo(target);
    EXPECT_TRUE(created.differences.empty());
    EXPECT_TRUE(contains(created.actions, "создана таблица trade_product"));
    EXPECT_TRUE(contains(created.actions, "удалён журнал шагов platform__migration"));
    EXPECT_TRUE(contains(created.actions, "версия модуля acme: 1"));

    const ReorganizationReport repeated = reorganizeTo(target);
    EXPECT_EQ(repeated.actions, Lines{});
    EXPECT_TRUE(repeated.differences.empty());
    EXPECT_EQ(value("SELECT count(*) FROM platform__module"), "3");
    EXPECT_EQ(value("SELECT to_regclass('platform__migration')"), "NULL");
}

// Record и его поле переименованы в одной версии; прежняя версия о новых именах не знает.
TEST_F(ReorganizationTest, RenamesByHintsBothWays) {
    const auto goods = [](bool renamed) {
        RecordDescriptor unit{"trade_unit", FieldSet({{"title", FieldType::string(50)}})};
        RecordDescriptor record{
            .name = renamed ? "trade_item" : "trade_goods",
            .fields = FieldSet({
                {.name = renamed ? "cost" : "price",
                 .type = FieldType::decimal(15, 2),
                 .previousNames = renamed ? Lines{"price"} : Lines{}},
                {"unit", FieldType::reference("trade_unit")},
            }),
            .tableParts = {{"lines", FieldSet({{"quantity", FieldType::integer()}})}},
            .previousNames = renamed ? Lines{"trade_goods"} : Lines{},
        };
        return targetOf(schemaOf({std::move(unit), std::move(record)}), {});
    };
    reorganizeTo(goods(false));
    insertSystem();
    insertRecord("trade_unit", kUnit, "title", "'шт'");
    insertRecord("trade_goods", kGoods, "price, unit", std::string("12.50, ") + kUnit);
    execute(std::string("INSERT INTO trade_goods__lines VALUES (") + kChange + ", " + kGoods +
            ", 1, 3)");
    insertChange("trade_goods", "price");

    const ReorganizationReport renamed = reorganizeTo(goods(true));
    EXPECT_TRUE(renamed.differences.empty());
    EXPECT_TRUE(renamed.losses.empty());
    EXPECT_TRUE(contains(renamed.actions, "таблица trade_goods переименована в trade_item"));
    EXPECT_TRUE(contains(renamed.actions, "колонка trade_item.price переименована в cost"));
    EXPECT_EQ(value("SELECT cost FROM trade_item"), "12.50");
    EXPECT_EQ(value("SELECT quantity FROM trade_item__lines"), "3");
    EXPECT_EQ(value("SELECT record || '.' || column_name FROM platform_change "
                    "JOIN platform_change_value ON change_id = id"),
              "trade_item.cost");
    // Индексы, ключи и первичный ключ переименованы вместе с таблицей: старые имена свободны.
    EXPECT_EQ(value("SELECT (SELECT count(*) FROM pg_class WHERE relname LIKE '%trade_goods%') + "
                    "(SELECT count(*) FROM pg_constraint WHERE conname LIKE '%trade_goods%')"),
              "0");

    const ReorganizationReport restored = reorganizeTo(goods(false));
    EXPECT_TRUE(restored.differences.empty());
    EXPECT_TRUE(restored.losses.empty());
    EXPECT_EQ(value("SELECT price FROM trade_goods"), "12.50");
    EXPECT_EQ(value("SELECT quantity FROM trade_goods__lines"), "3");
    EXPECT_EQ(value("SELECT table_name || '.' || column_name FROM platform_change_value"),
              "trade_goods.price");

    EXPECT_TRUE(reorganizeTo(goods(true)).differences.empty());
    EXPECT_EQ(value("SELECT cost FROM trade_item"), "12.50");
}

TEST_F(ReorganizationTest, AmbiguousRenameChangesNothing) {
    reorganizeTo(targetOf(schemaOf({{"trade_goods", FieldSet({
                                                        {"price", FieldType::decimal(15, 2)},
                                                        {"cost", FieldType::decimal(15, 2)},
                                                    })}}),
                          {}));
    const Target ambiguous =
        targetOf(schemaOf({{"trade_goods", FieldSet({{.name = "amount",
                                                      .type = FieldType::decimal(15, 2),
                                                      .previousNames = {"price", "cost"}}})}}),
                 {});

    EXPECT_THROW(reorganizeTo(ambiguous), StorageError);
    EXPECT_EQ(value("SELECT count(*) FROM information_schema.columns "
                    "WHERE table_name = 'trade_goods' AND column_name IN ('price', 'cost')"),
              "2");
}

TEST_F(ReorganizationTest, ChangesTypeOnlyWithoutChangingValues) {
    const auto goods = [](std::size_t titleLength, FieldType price) {
        return targetOf(schemaOf({{"trade_goods", FieldSet({
                                                      {"title", FieldType::string(titleLength)},
                                                      {"price", price},
                                                  })}}),
                        {});
    };
    reorganizeTo(goods(10, FieldType::decimal(15, 2)));
    insertSystem();
    insertRecord("trade_goods", kGoods, "title, price", "'Болт М8х40', 12.00");

    const ReorganizationReport widened = reorganizeTo(goods(50, FieldType::integer()));
    EXPECT_TRUE(widened.differences.empty());
    EXPECT_TRUE(
        contains(widened.actions, "изменена колонка trade_goods.title: string(10) → string(50)"));
    EXPECT_EQ(value("SELECT title || ' ' || price FROM trade_goods"), "Болт М8х40 12");

    EXPECT_THROW(reorganizeTo(goods(5, FieldType::integer())), StorageError);
    EXPECT_EQ(value("SELECT title FROM trade_goods"), "Болт М8х40");
}

TEST_F(ReorganizationTest, DropsUndescribedColumnsAndTables) {
    reorganizeTo(targetOf(schemaOf({{"trade_goods", FieldSet({
                                                        {"title", FieldType::text()},
                                                        {"price", FieldType::decimal(15, 2)},
                                                    })},
                                    {"trade_unit", FieldSet({{"title", FieldType::text()}})}}),
                          {}));
    insertSystem();
    insertRecord("trade_goods", kGoods, "title, price", "'Болт', 12.50");
    insertRecord("trade_unit", kUnit, "title", "'шт'");
    insertChange("trade_goods", "price");

    const ReorganizationReport dropped = reorganizeTo(
        targetOf(schemaOf({{"trade_goods", FieldSet({{"title", FieldType::text()}})}}), {}));
    EXPECT_TRUE(dropped.differences.empty());
    EXPECT_EQ(dropped.losses,
              (std::vector<DataLoss>{{"trade_goods", "price", 1}, {"trade_unit", "", 1}}));
    EXPECT_TRUE(contains(dropped.actions, "удалена таблица trade_unit"));
    EXPECT_EQ(value("SELECT title FROM trade_goods"), "Болт");
    EXPECT_EQ(value("SELECT to_regclass('trade_unit')"), "NULL");
    // Новое поле price не получит историю удалённого.
    EXPECT_EQ(value("SELECT column_name LIKE 'price (удалено %)' FROM platform_change_value"), "t");
}

TEST_F(ReorganizationTest, HandlersRunOnlyWhenVersionGrows) {
    execute("CREATE TABLE audit_run (step SERIAL, version INTEGER)");
    const auto trade = [](int version) {
        std::vector<UpdateHandler> handlers;
        for (int handler = 1; handler <= version; ++handler) {
            handlers.push_back(sqlHandler(
                handler, "note_run_" + std::to_string(handler),
                {{DatabaseEngine::PostgreSql,
                  "INSERT INTO audit_run (version) VALUES (" + std::to_string(handler) + ")"}}));
        }
        return Target{{}, {}, {{"trade", version, std::move(handlers)}}};
    };
    const auto runs = [this] {
        return value("SELECT string_agg(version::text, ',' ORDER BY step) FROM audit_run");
    };

    EXPECT_TRUE(contains(reorganizeTo(trade(2)).actions, "выполнен обработчик trade 2 note_run_2"));
    EXPECT_EQ(runs(), "1,2");
    EXPECT_TRUE(contains(reorganizeTo(trade(1)).actions, "версия модуля trade: 2 → 1"));
    EXPECT_EQ(runs(), "1,2");
    reorganizeTo(trade(2));
    EXPECT_EQ(runs(), "1,2,2");
}
