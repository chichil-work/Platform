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
using platform::kernel::FieldDescriptor;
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
constexpr const char* kNut = "'00000000-0000-7000-8000-000000000004'";

// Модуль platform и Record модуля trade.
Schema schemaOf(std::vector<RecordDescriptor> records) {
    SchemaBuilder builder;
    platform::kernel::addModule(builder, platform::kernel::PlatformModule());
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

    // Окончательное удаление в своей транзакции.
    std::vector<DeletedObject> purge() {
        const auto transaction = connection_->begin();
        std::vector<DeletedObject> purged = purgeDeleted(*transaction, connection_->dialect());
        transaction->commit();
        return purged;
    }

private:
    std::optional<TemporaryDatabase> database_;
    std::unique_ptr<Connection> connection_;
};

} // namespace

TEST_F(ReorganizationTest, CreatesTablesOnce) {
    const Target target = targetOf(makeTestSchema(), {});

    const ReorganizationReport created = reorganizeTo(target);
    EXPECT_TRUE(created.differences.empty());
    EXPECT_TRUE(contains(created.actions, "создана таблица trade_product"));
    EXPECT_TRUE(contains(created.actions, "версия модуля acme: 1"));

    const ReorganizationReport repeated = reorganizeTo(target);
    EXPECT_EQ(repeated.actions, Lines{});
    EXPECT_TRUE(repeated.differences.empty());
    EXPECT_EQ(value("SELECT count(*) FROM platform__module"), "3");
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
                 .previousNames = renamed ? Lines{"price"} : Lines{},
                 .sortable = true},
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
    // Кроме NOT NULL: с PostgreSQL 18 у него тоже есть имя, но занятое оно никому не мешает.
    EXPECT_EQ(value("SELECT (SELECT count(*) FROM pg_class WHERE relname LIKE '%trade_goods%') + "
                    "(SELECT count(*) FROM pg_constraint WHERE conname LIKE '%trade_goods%' "
                    "AND contype <> 'n')"),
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

    // Подсказке подходят сразу две колонки: не меняется ничего.
    const Target ambiguous =
        targetOf(schemaOf({{"trade_item", FieldSet({{.name = "amount",
                                                     .type = FieldType::decimal(15, 2),
                                                     .previousNames = {"cost", "unit"}}})}}),
                 {});
    EXPECT_THROW(reorganizeTo(ambiguous), StorageError);
    EXPECT_EQ(value("SELECT count(*) FROM information_schema.columns "
                    "WHERE table_name = 'trade_item' AND column_name IN ('cost', 'unit')"),
              "2");
}

// Поместится ли значение, решает таблица преобразований D-052. Что изменится, остаётся в копии.
TEST_F(ReorganizationTest, ChangingTypeKeepsPreviousValues) {
    // Название шире 5 символов - ещё и сортируемое: индекс появляется, переживает смену типа
    // и исчезает.
    const auto goods = [](std::size_t titleLength, FieldType price, FieldType code,
                          FieldType made = FieldType::text(),
                          FieldType checked = FieldType::text()) {
        return targetOf(schemaOf({{"trade_goods", FieldSet({
                                                      {.name = "title",
                                                       .type = FieldType::string(titleLength),
                                                       .sortable = titleLength > 5},
                                                      {"price", price},
                                                      {"code", code},
                                                      {"made", made},
                                                      {"checked", checked},
                                                  })}}),
                        {});
    };
    reorganizeTo(goods(10, FieldType::decimal(15, 2), FieldType::text()));
    insertSystem();
    // PostgreSQL принимает и такие даты, как у гайки, а платформа их не прочитала бы.
    insertRecord("trade_goods", kGoods, "title, price, code, made, checked",
                 "'Болт М8х40', 12.00, ' 42 ', '2026-12-17', '9999-12-31 23:59:59+00'");
    insertRecord("trade_goods", kNut, "title, price, code, made, checked",
                 "'Гайка', 3.00, 'М8', 'infinity', '20026-12-17 10:20:30+00'");

    const ReorganizationReport widened =
        reorganizeTo(goods(50, FieldType::integer(), FieldType::text()));
    EXPECT_TRUE(widened.differences.empty());
    EXPECT_TRUE(widened.losses.empty());
    EXPECT_TRUE(contains(widened.actions,
                         "изменена колонка trade_goods.title: string(10), с индексом для "
                         "списка → string(50), с индексом для списка"));
    EXPECT_EQ(value("SELECT string_agg(title || ' ' || price, ', ' ORDER BY price) "
                    "FROM trade_goods"),
              "Гайка 3, Болт М8х40 12");

    const Target narrow = goods(5, FieldType::integer(), FieldType::integer(), FieldType::date(),
                                FieldType::dateTime());
    const ReorganizationReport narrowed = reorganizeTo(narrow);
    EXPECT_TRUE(narrowed.differences.empty());
    EXPECT_EQ(narrowed.losses,
              (std::vector<DataLoss>{{"trade_goods", "title", 1, "title__deleted"},
                                     {"trade_goods", "code", 1, "code__deleted"},
                                     {"trade_goods", "made", 1, "made__deleted"},
                                     {"trade_goods", "checked", 1, "checked__deleted"}}));
    EXPECT_EQ(value("SELECT string_agg(title || '|' || coalesce(code::text, '-') || '|' || "
                    "title__deleted || '|' || code__deleted, ', ' ORDER BY price) "
                    "FROM trade_goods"),
              "Гайка|-|Гайка|М8, Болт |42|Болт М8х40| 42 ");
    EXPECT_EQ(value("SELECT string_agg(coalesce(made::text, '-') || '|' || "
                    "coalesce(checked::text, '-') || '|' || made__deleted || '|' || "
                    "checked__deleted, ', ' ORDER BY price DESC) FROM trade_goods"),
              "2026-12-17|9999-12-31 23:59:59+00|2026-12-17|9999-12-31 23:59:59+00, "
              "-|-|infinity|20026-12-17 10:20:30+00");
    EXPECT_EQ(reorganizeTo(narrow).actions, Lines{});

    // Остальные строки таблицы. У первой записи значения сохраняются, у второй - меняются.
    const auto mix = [](const std::vector<FieldType>& types) {
        std::vector<FieldDescriptor> fields;
        for (std::size_t i = 0; i < types.size(); ++i) {
            fields.push_back({"f" + std::to_string(i), types[i]});
        }
        return targetOf(schemaOf({{"trade_mix", FieldSet(std::move(fields))}}), {});
    };
    reorganizeTo(mix({FieldType::decimal(15, 2), FieldType::integer(), FieldType::integer(),
                      FieldType::boolean(), FieldType::text(), FieldType::dateTime(),
                      FieldType::date(), FieldType::date()}));
    const std::string columns = "f0, f1, f2, f3, f4, f5, f6, f7";
    insertRecord("trade_mix", kGoods, columns,
                 "1.20, 99, 1, true, ' 2.5 ', '2026-12-17 00:00+00', '2026-12-17', '2026-12-17'");
    insertRecord("trade_mix", kNut, columns,
                 "1.25, 100, 7, false, '2.55', '2026-12-17 23:30+00', '2026-12-18', '2026-12-18'");
    const ReorganizationReport mixed =
        reorganizeTo(mix({FieldType::decimal(4, 1), FieldType::decimal(3, 1), FieldType::boolean(),
                          FieldType::integer(), FieldType::decimal(4, 1), FieldType::date(),
                          FieldType::dateTime(), FieldType::string(10)}));
    EXPECT_TRUE(mixed.differences.empty());
    EXPECT_EQ(mixed.losses, (std::vector<DataLoss>{{"trade_mix", "f0", 1, "f0__deleted"},
                                                   {"trade_mix", "f1", 1, "f1__deleted"},
                                                   {"trade_mix", "f2", 1, "f2__deleted"},
                                                   {"trade_mix", "f4", 1, "f4__deleted"},
                                                   {"trade_mix", "f5", 1, "f5__deleted"}}));
    EXPECT_EQ(value("SELECT string_agg(concat_ws('|', f0, coalesce(f1::text, '-'), f2, f3, f4, f5, "
                    "f6 AT TIME ZONE 'UTC', f7), ', ' ORDER BY id) FROM trade_mix"),
              "1.2|99.0|t|1|2.5|2026-12-17|2026-12-17 00:00:00|2026-12-17, "
              "1.2|-|t|0|2.5|2026-12-17|2026-12-18 00:00:00|2026-12-18");
}

TEST(Reorganization, DeletedNamesFitAndDoNotRepeat) {
    const auto none = [](const std::string&) { return false; };
    EXPECT_EQ(deletedName("price", none), "price__deleted");
    EXPECT_EQ(
        deletedName("price", [](const std::string& name) { return name == "price__deleted"; }),
        "price__deleted_2");

    const std::string longest(63, 'a');
    const std::string first = std::string(54, 'a') + "__deleted";
    EXPECT_EQ(deletedName(longest, none), first);
    EXPECT_EQ(deletedName(longest, [&first](const std::string& name) { return name == first; }),
              std::string(52, 'a') + "__deleted_2");
}

// Поле и таблица с данными переименовываются в __deleted, пустое поле удаляется. Описание прежней
// версии возвращает их с данными и ссылками, purgeDeleted удаляет окончательно.
TEST_F(ReorganizationTest, SoftDeletesRestoresAndPurges) {
    const auto goods = [](bool full) {
        std::vector<RecordDescriptor> records;
        if (full) {
            records.push_back({"trade_unit", FieldSet({{"title", FieldType::text()}})});
            records.push_back({"trade_goods", FieldSet({
                                                  {"title", FieldType::text()},
                                                  {"price", FieldType::decimal(15, 2)},
                                                  {"note", FieldType::text()},
                                                  {"unit", FieldType::reference("trade_unit")},
                                              })});
        } else {
            records.push_back({"trade_goods", FieldSet({{"title", FieldType::text()}})});
        }
        return targetOf(schemaOf(std::move(records)), {});
    };
    reorganizeTo(goods(true));
    insertSystem();
    insertRecord("trade_unit", kUnit, "title", "'шт'");
    insertRecord("trade_goods", kGoods, "title, price, unit",
                 std::string("'Болт', 12.50, ") + kUnit);
    insertChange("trade_goods", "price");

    const ReorganizationReport removed = reorganizeTo(goods(false));
    EXPECT_TRUE(removed.differences.empty());
    EXPECT_TRUE(removed.losses.empty());
    EXPECT_TRUE(contains(removed.actions, "удалена пустая колонка trade_goods.note"));
    EXPECT_TRUE(
        contains(removed.actions, "удалена таблица trade_unit, данные в trade_unit__deleted"));
    EXPECT_EQ(value("SELECT price__deleted || ' ' || (SELECT title FROM trade_unit__deleted "
                    "WHERE id = unit__deleted) FROM trade_goods"),
              "12.50 шт");
    EXPECT_EQ(value("SELECT column_name FROM platform_change_value"), "price__deleted");
    EXPECT_EQ(reorganizeTo(goods(false)).actions, Lines{});

    const ReorganizationReport restored = reorganizeTo(goods(true));
    EXPECT_TRUE(restored.differences.empty());
    EXPECT_TRUE(restored.losses.empty());
    EXPECT_TRUE(contains(restored.actions, "возвращена таблица trade_unit из trade_unit__deleted"));
    EXPECT_TRUE(
        contains(restored.actions, "возвращена колонка trade_goods.price из price__deleted"));
    EXPECT_EQ(value("SELECT g.price || ' ' || u.title FROM trade_goods g "
                    "JOIN trade_unit u ON u.id = g.unit"),
              "12.50 шт");
    EXPECT_EQ(value("SELECT column_name FROM platform_change_value"), "price");
    EXPECT_EQ(value("SELECT count(*) FROM platform__deleted"), "0");

    reorganizeTo(goods(false));
    EXPECT_EQ(purge().size(), 3U);
    EXPECT_EQ(value("SELECT count(*) FROM information_schema.columns WHERE table_name = "
                    "'trade_goods' AND column_name IN ('price__deleted', 'unit__deleted')"),
              "0");
    EXPECT_EQ(value("SELECT to_regclass('trade_unit__deleted')"), "NULL");
    EXPECT_EQ(value("SELECT count(*) FROM platform__deleted"), "0");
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
