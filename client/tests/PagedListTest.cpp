#include <platform/client/ListFilter.hpp>
#include <platform/client/PagedList.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using platform::client::Callback;
using platform::client::PagedList;
using platform::client::Result;
using platform::kernel::ListPage;
using platform::kernel::ListPosition;
using platform::kernel::ListQuery;
using platform::kernel::ListRow;
using platform::kernel::Uuid;

// Сервер из одного списка: строки по возрастанию числа, ответы - по команде.
class Source {
public:
    Source() {
        for (int i = 0; i < 350; ++i) {
            add(i * 10);
        }
    }

    Uuid add(int number) {
        const Uuid id = Uuid::generateV7();
        items_.push_back({number, id});
        sort();
        return id;
    }
    void remove(int number) {
        std::erase_if(items_, [number](const Item& item) { return item.number == number; });
    }
    void move(int from, int to) {
        for (Item& item : items_) {
            if (item.number == from) {
                item.number = to;
            }
        }
        sort();
    }

    PagedList::Fetch fetch() {
        return [this](const ListQuery& query, Callback<ListPage> done) {
            ++requests;
            waiting_ =
                std::make_unique<std::pair<ListQuery, Callback<ListPage>>>(query, std::move(done));
        };
    }

    bool isAsked() const { return waiting_ != nullptr; }

    void answer() {
        const auto asked = std::move(waiting_);
        const ListQuery& query = asked->first;
        std::size_t from = 0;
        if (query.after) {
            const auto number = std::get<std::int64_t>(query.after->value);
            while (from < items_.size() && items_[from].number <= number) {
                ++from;
            }
        }
        ListPage page;
        for (std::size_t i = from; i < items_.size() && page.rows.size() < query.limit; ++i) {
            platform::kernel::ListRow row;
            row.id = items_[i].id;
            row.version = items_[i].number;
            page.rows.push_back(std::move(row));
        }
        if (from + page.rows.size() < items_.size()) {
            page.next = ListPosition{std::int64_t{page.rows.back().version}, page.rows.back().id};
        }
        asked->second(Result<ListPage>(std::move(page)));
    }

    void answerAll() {
        while (isAsked()) {
            answer();
        }
    }

    void refuse() {
        const auto asked = std::move(waiting_);
        asked->second(Result<ListPage>(std::make_exception_ptr(std::runtime_error("отказ"))));
    }

    std::vector<int> numbers(std::size_t count) const {
        std::vector<int> result;
        for (std::size_t i = 0; i < std::min(count, items_.size()); ++i) {
            result.push_back(items_[i].number);
        }
        return result;
    }

    int requests = 0;

private:
    struct Item {
        int number;
        Uuid id;
    };
    void sort() {
        std::sort(items_.begin(), items_.end(),
                  [](const Item& a, const Item& b) { return a.number < b.number; });
    }
    std::vector<Item> items_;
    std::unique_ptr<std::pair<ListQuery, Callback<ListPage>>> waiting_;
};

std::vector<int> numbers(const PagedList& list) {
    std::vector<int> result;
    for (const ListRow& row : list.rows()) {
        result.push_back(static_cast<int>(row.version));
    }
    return result;
}

// Прокручивает до конца: всё, что есть на сервере, по одному разу и по порядку.
void expectWhole(PagedList& list, Source& source) {
    list.show(0, 19);
    source.answerAll();
    for (int i = 0; i < 100; ++i) {
        const std::size_t size = list.rows().size();
        for (std::size_t top = 0; top < size; top += 20) {
            list.show(top, top + 19);
            source.answerAll();
        }
        if (!list.hasMore() && list.rows().size() == size) {
            break;
        }
    }
    EXPECT_EQ(numbers(list), source.numbers(1000));
}

TEST(PagedList, LoadsByPartsAheadOfView) {
    Source source;
    PagedList list({.record = "x"}, source.fetch(), [] {});
    EXPECT_FALSE(source.isAsked());
    list.show(0, 19);
    source.answerAll();
    EXPECT_EQ(list.rows().size(), 100U);
    EXPECT_TRUE(list.hasMore());
    list.show(30, 49);
    EXPECT_FALSE(source.isAsked());
    // До конца загруженного близко: следующая часть - заранее.
    list.show(40, 59);
    source.answerAll();
    EXPECT_EQ(list.rows().size(), 200U);
    expectWhole(list, source);
    EXPECT_FALSE(list.hasMore());
}

TEST(PagedList, RereadsVisibleWithoutRepeatsAndGaps) {
    Source source;
    PagedList list({.record = "x"}, source.fetch(), [] {});
    expectWhole(list, source);
    const auto changed = [&](std::size_t top) {
        list.show(top, top + 19);
        source.answerAll();
        list.invalidate();
        source.answerAll();
    };
    {
        SCOPED_TRACE("вставка сверху, пока видна дальняя часть");
        list.show(150, 169);
        source.add(5);
        list.invalidate();
        source.answerAll();
        expectWhole(list, source);
    }
    {
        SCOPED_TRACE("удалили строку на стыке частей");
        source.remove(static_cast<int>(list.rows().at(99).version));
        changed(90);
        expectWhole(list, source);
    }
    {
        SCOPED_TRACE("строка переехала из дальней части в первую");
        source.move(2000, 15);
        changed(0);
        expectWhole(list, source);
    }
    {
        SCOPED_TRACE("добавили в конец");
        source.add(100'000);
        changed(0);
        expectWhole(list, source);
    }
    {
        SCOPED_TRACE("средняя часть стала последней");
        for (int number = 1500; number <= 100'000; number += 10) {
            source.remove(number);
        }
        changed(140);
        expectWhole(list, source);
        EXPECT_FALSE(list.hasMore());
    }
    {
        SCOPED_TRACE("видна только первая часть: остальные не читаются");
        list.show(0, 19);
        source.answerAll();
        const int before = source.requests;
        list.invalidate();
        source.answerAll();
        EXPECT_EQ(source.requests, before + 1);
    }
}

TEST(PagedList, ForgetsLateRepliesAndStopsOnRefusal) {
    Source source;
    int changes = 0;
    PagedList list({.record = "x"}, source.fetch(), [&changes] { ++changes; });
    {
        SCOPED_TRACE("уведомление во время запроса");
        list.show(0, 19);
        list.invalidate();
        source.answer();
        EXPECT_TRUE(source.isAsked());
        source.answerAll();
    }
    {
        SCOPED_TRACE("ответ на прежний запрос после смены сортировки");
        list.invalidate();
        ASSERT_TRUE(source.isAsked());
        const int before = source.requests;
        list.setQuery({.record = "x", .withDeleted = true});
        EXPECT_EQ(source.requests, before + 1);
        EXPECT_TRUE(list.rows().empty());
        source.answerAll();
        EXPECT_EQ(list.rows().size(), 100U);
    }
    {
        SCOPED_TRACE("отказ не повторяется сам");
        list.invalidate();
        source.refuse();
        EXPECT_EQ(list.problem(), "отказ");
        list.show(0, 19);
        EXPECT_FALSE(source.isAsked());
        EXPECT_EQ(list.rows().size(), 100U);
        list.invalidate();
        EXPECT_TRUE(list.problem().empty());
        source.answerAll();
    }
    EXPECT_GT(changes, 0);
}

TEST(ListFilter, ReadsValuesAsPeopleWriteThem) {
    using platform::client::parseFilterValue;
    using platform::kernel::FieldType;
    using platform::kernel::Value;
    EXPECT_EQ(parseFilterValue(FieldType::date(), "29.12.2026"),
              parseFilterValue(FieldType::date(), "2026-12-29"));
    EXPECT_TRUE(parseFilterValue(FieldType::date(), "29.12.2026").has_value());
    EXPECT_EQ(parseFilterValue(FieldType::decimal(10, 2), "1,5"),
              Value(platform::kernel::Decimal(15, 1)));
    EXPECT_EQ(parseFilterValue(FieldType::boolean(), "Да"), Value(true));
    EXPECT_EQ(parseFilterValue(FieldType::string(10), "шт"), Value(std::string("шт")));
    EXPECT_FALSE(parseFilterValue(FieldType::integer(), "много").has_value());
    EXPECT_FALSE(parseFilterValue(FieldType::string(10), "").has_value());
}

} // namespace
