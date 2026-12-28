#include "TestDatabase.hpp"
#include "TestSchema.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/storage/RecordList.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace platform::storage;
using platform::kernel::Comparison;
using platform::kernel::Date;
using platform::kernel::DateTime;
using platform::kernel::Decimal;
using platform::kernel::KernelError;
using platform::kernel::ListPage;
using platform::kernel::ListQuery;
using platform::kernel::ListRow;
using platform::kernel::ListSort;
using platform::kernel::Schema;
using platform::kernel::Uuid;
using platform::kernel::Value;

namespace {

constexpr const char* kSystem = "'00000000-0000-8000-8000-000000000003'";
constexpr const char* kUnit = "00000000-0000-7000-8000-000000000001";

struct Product {
    int number = 0;
    // Минута создания: у нескольких товаров одна.
    int minute = 0;
    std::optional<Decimal> price;
    bool deleted = false;
    std::string title = "Болт";
};

const std::vector<Product> kProducts = {
    {1, 5, Decimal(300, 2)},
    {2, 5, Decimal(100, 2), false, "Гайка М8"},
    {3, 1, std::nullopt},
    {4, 5, Decimal(100, 2)},
    {5, 2, std::nullopt, true},
    {6, 9, Decimal(200, 2), true},
    {7, 1, Decimal(100, 2), false, "гайка"},
    {8, 2, std::nullopt},
};

Uuid idOf(int number) {
    return Uuid::parse("00000000-0000-7000-8000-00000000010" + std::to_string(number)).value();
}

int numberOf(const ListRow& row) {
    return row.id.toString().back() - '0';
}

class RecordListTest : public test::DatabaseTest {
protected:
    void SetUp() override {
        DatabaseTest::SetUp();
        if (IsSkipped()) {
            return;
        }
        database_.emplace(server());
        connection_ = database_->connect();
        connection_->execute(connection_->dialect().createTables(describeTables(schema_)));
        insert("platform_user", kSystem, 0, false, "name", "'Система'");
        insert("trade_unit", "'" + std::string(kUnit) + "'", 0, false, "title", "'шт'");
        for (const Product& product : kProducts) {
            insert("trade_product", "'" + idOf(product.number).toString() + "'", product.minute,
                   product.deleted, "title, price, unit",
                   "'" + product.title + "', " +
                       (product.price ? product.price->toString() : "NULL") + ", '" + kUnit + "'");
        }
    }

    ListPage read(const ListQuery& query, const AccessRights& rights = {true, {}}) {
        return readList(*connection_->beginSnapshot(), connection_->dialect(), schema_, rights,
                        query);
    }

    // Весь список частями по limit строк: номера товаров.
    std::vector<int> readAll(ListQuery query, std::size_t limit) {
        query.limit = limit;
        std::vector<int> numbers;
        for (;;) {
            const ListPage page = read(query);
            EXPECT_LE(page.rows.size(), limit);
            for (const ListRow& row : page.rows) {
                numbers.push_back(numberOf(row));
            }
            if (!page.next || numbers.size() > kProducts.size()) {
                return numbers;
            }
            query.after = page.next;
        }
    }

    // План запроса, когда читать таблицу подряд и сортировать запрещено.
    std::string plan(const ListSelect& select, const Transaction::Row& parameters) {
        const auto transaction = connection_->begin();
        for (const char* name :
             {"enable_seqscan", "enable_sort", "enable_incremental_sort", "enable_bitmapscan"}) {
            transaction->execute("SET LOCAL " + std::string(name) + " = off");
        }
        std::string text;
        for (const Transaction::Row& row : transaction->query(
                 "EXPLAIN " + connection_->dialect().selectList(select), parameters)) {
            text += row.at(0).value() + "\n";
        }
        return text;
    }

    void execute(const std::string& statement) { connection_->execute({statement}); }

private:
    void insert(const std::string& table, const std::string& id, int minute, bool deleted,
                const std::string& columns, const std::string& values) {
        const std::string time = "'2026-12-01 10:0" + std::to_string(minute) + ":00+00'";
        connection_->execute({"INSERT INTO " + table +
                              " (id, version, deleted, created_by, created_at, updated_by, "
                              "updated_at, " +
                              columns + ") VALUES (" + id + ", 1, " + (deleted ? "true" : "false") +
                              ", " + kSystem + ", " + time + ", " + kSystem + ", " + time + ", " +
                              values + ")"});
    }

    const Schema schema_ = test::makeTestSchema();
    std::optional<test::TemporaryDatabase> database_;
    std::unique_ptr<Connection> connection_;
};

} // namespace

// Части идут без пропусков и повторов при одинаковых и пустых значениях, в обе стороны (D-097).
TEST_F(RecordListTest, PagesKeepOrderBothWays) {
    const ListQuery byDefault{.record = "trade_product"};
    // Созданные последними - первыми, при равных датах по id (D-102).
    EXPECT_EQ(readAll(byDefault, 100), (std::vector<int>{4, 2, 1, 8, 7, 3}));

    for (const std::string& field :
         {std::string("created_at"), std::string("id"), std::string("price")}) {
        for (const bool descending : {false, true}) {
            SCOPED_TRACE(field + (descending ? " по убыванию" : " по возрастанию"));
            std::vector<Product> expected = kProducts;
            std::sort(expected.begin(), expected.end(), [&](const Product& a, const Product& b) {
                if (field == "price" && a.price.has_value() != b.price.has_value()) {
                    // Пустые в конце в обе стороны.
                    return a.price.has_value();
                }
                const Product& left = descending ? b : a;
                const Product& right = descending ? a : b;
                if (field == "price" && left.price != right.price) {
                    return left.price < right.price;
                }
                if (field == "created_at" && left.minute != right.minute) {
                    return left.minute < right.minute;
                }
                return left.number < right.number;
            });
            std::vector<int> numbers;
            for (const Product& product : expected) {
                numbers.push_back(product.number);
            }
            const ListQuery query{.record = "trade_product",
                                  .sort = ListSort{field, descending},
                                  .withDeleted = true};
            for (const std::size_t limit : {1U, 2U, 3U, 5U, 8U, 9U}) {
                EXPECT_EQ(readAll(query, limit), numbers) << "по " << limit;
            }
        }
    }
    {
        SCOPED_TRACE("порядок даёт индекс");
        for (const bool descending : {false, true}) {
            ListSelect select{.table = "trade_product",
                              .columns = {{"id"}, {"unit", "trade_unit", "title"}},
                              .sort = "price",
                              .descending = descending,
                              .after = true,
                              .limit = 51};
            std::string text = plan(select, {"1.00", idOf(4).toString()});
            EXPECT_NE(text.find("sx_trade_product__price"), std::string::npos) << text;
            EXPECT_NE(text.find("ROW(price, id)"), std::string::npos) << text;
            EXPECT_EQ(text.find("Sort"), std::string::npos) << text;

            select.emptySort = true;
            text = plan(select, {idOf(4).toString()});
            EXPECT_NE(text.find("sx_trade_product__price"), std::string::npos) << text;
            EXPECT_EQ(text.find("Sort"), std::string::npos) << text;
        }
    }
}

TEST_F(RecordListTest, AppliesConditionsAndRights) {
    const auto find = [this](const std::string& field, Comparison comparison, Value value = {}) {
        return readAll({.record = "trade_product",
                        .conditions = {{field, comparison, std::move(value)}},
                        .sort = ListSort{"id", false}},
                       2);
    };
    const Value hundred = Decimal(100, 2);
    EXPECT_EQ(find("price", Comparison::Equal, hundred), (std::vector<int>{2, 4, 7}));
    EXPECT_EQ(find("price", Comparison::NotEqual, hundred), (std::vector<int>{1, 3, 8}));
    EXPECT_EQ(find("price", Comparison::Greater, hundred), (std::vector<int>{1}));
    EXPECT_EQ(find("price", Comparison::Less, Decimal(300, 2)), (std::vector<int>{2, 4, 7}));
    EXPECT_EQ(find("price", Comparison::Empty), (std::vector<int>{3, 8}));
    EXPECT_EQ(find("price", Comparison::NotEmpty), (std::vector<int>{1, 2, 4, 7}));
    EXPECT_EQ(find("title", Comparison::Contains, std::string("ГАЙ")), (std::vector<int>{2, 7}));
    // Знаки шаблона - обычные символы.
    EXPECT_EQ(find("title", Comparison::Contains, std::string("%")), std::vector<int>{});
    EXPECT_EQ(find("unit", Comparison::Equal, Uuid::parse(kUnit).value()).size(), 6U);
    EXPECT_EQ(find("created_at", Comparison::Less, DateTime::parse("2026-12-01T10:02:00Z").value()),
              (std::vector<int>{3, 7}));
    {
        SCOPED_TRACE("несколько условий вместе с продолжением");
        EXPECT_EQ(readAll({.record = "trade_product",
                           .conditions = {{"title", Comparison::Equal, std::string("Болт")},
                                          {"price", Comparison::NotEmpty},
                                          {"unit", Comparison::Equal, Uuid::parse(kUnit).value()}},
                           .sort = ListSort{"price", true}},
                          1),
                  (std::vector<int>{1, 4}));
    }

    ListQuery query{.record = "trade_product", .fields = {"unit", "price"}, .limit = 1};
    {
        SCOPED_TRACE("строка и представление ссылки");
        const ListPage page = read(query);
        ASSERT_EQ(page.rows.size(), 1U);
        const ListRow& row = page.rows.front();
        EXPECT_EQ(numberOf(row), 4);
        EXPECT_EQ(row.version, 1);
        EXPECT_FALSE(row.deleted);
        EXPECT_EQ(row.createdAt, DateTime::parse("2026-12-01T10:05:00Z").value());
        ASSERT_EQ(row.cells.size(), 2U);
        EXPECT_EQ(row.cells[0].value, Value(Uuid::parse(kUnit).value()));
        EXPECT_EQ(row.cells[0].presentation, Value(std::string("шт")));
        EXPECT_EQ(row.cells[1].value, hundred);
        EXPECT_EQ(row.cells[1].presentation, Value{});
    }
    {
        SCOPED_TRACE("права");
        const AccessRights products(false, {{"trade_product", {.read = true}}});
        const ListPage page = read(query, products);
        ASSERT_EQ(page.rows.size(), 1U);
        EXPECT_EQ(page.rows.front().cells[0].value, Value(Uuid::parse(kUnit).value()));
        // Читать единицы нельзя, а узнать, какая она, можно (D-138).
        EXPECT_EQ(page.rows.front().cells[0].presentation, Value(std::string("шт")));

        const ListPage empty = read(query, AccessRights(false, {{"trade_unit", {.read = true}}}));
        EXPECT_TRUE(empty.rows.empty());
        EXPECT_FALSE(empty.next);
    }
    {
        SCOPED_TRACE("длинный текст приходит началом");
        const auto note = [&](const std::string& text) {
            execute("UPDATE trade_product SET note = '" + text + "' WHERE id = '" +
                    idOf(4).toString() + "'");
            return read({.record = "trade_product", .fields = {"note"}, .limit = 1})
                .rows.at(0)
                .cells.at(0)
                .value;
        };
        std::string text;
        for (std::size_t i = 0; i < platform::kernel::kMaxListText; ++i) {
            text += "я";
        }
        EXPECT_EQ(note(text), Value(text));
        EXPECT_EQ(note(text + "я"), Value(text + "…"));
    }
    {
        SCOPED_TRACE("неверные запросы");
        const auto rejected = [&](const ListQuery& wrong) {
            EXPECT_THROW(read(wrong), KernelError);
        };
        rejected({.record = "trade_order"});
        rejected({.record = "trade_product", .limit = 0});
        rejected({.record = "trade_product", .limit = 501});
        rejected({.record = "trade_product", .fields = {"weight"}});
        rejected({.record = "trade_product", .fields = {"price", "price"}});
        rejected({.record = "trade_product",
                  .conditions = std::vector<platform::kernel::ListCondition>(
                      platform::kernel::kMaxListConditions + 1, {"price", Comparison::Empty})});
        rejected({.record = "trade_product", .sort = ListSort{"title", false}});
        rejected({.record = "trade_product",
                  .sort = ListSort{"price", false},
                  .after = {{Value(std::string("12")), idOf(1)}}});
        const std::vector<platform::kernel::ListCondition> wrong = {
            {"weight", Comparison::Empty},
            {"price", Comparison::Equal},
            {"price", Comparison::Equal, std::string("12")},
            {"price", Comparison::Contains, std::string("1")},
            {"title", Comparison::Contains, std::string()},
            {"title", Comparison::Contains, std::string("а\0б", 5)},
            {"unit", Comparison::Greater, Uuid::parse(kUnit).value()},
            {"active", Comparison::Less, true},
        };
        for (const platform::kernel::ListCondition& condition : wrong) {
            rejected({.record = "trade_product", .conditions = {condition}});
        }
    }
}
