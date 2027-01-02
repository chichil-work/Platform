#pragma once

#include <platform/client/PagedList.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Uuid.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace platform::client::test {

// Сервер из одного списка: 350 строк по возрастанию числа, ответы - по команде. Число лежит в
// версии строки, а в каждой её ячейке - "Строка ЧИСЛО". Сортировку и условия не применяет, их
// проверяют по asked().
class ListSource {
public:
    ListSource() {
        for (int i = 0; i < 350; ++i) {
            add(i * 10);
        }
    }

    void add(int number) {
        items_.push_back({number, kernel::Uuid::generateV7()});
        sort();
    }
    void remove(int number) {
        std::erase_if(items_, [number](const Item& item) { return item.number == number; });
    }
    void clear() { items_.clear(); }
    void move(int from, int to) {
        for (Item& item : items_) {
            if (item.number == from) {
                item.number = to;
            }
        }
        sort();
    }

    PagedList::Fetch fetch() {
        return [this](const kernel::ListQuery& query, Callback<kernel::ListPage> done) {
            ++requests;
            asked_ = query;
            waiting_ = std::make_unique<Callback<kernel::ListPage>>(std::move(done));
        };
    }

    // Есть запрос без ответа.
    bool isAsked() const { return waiting_ != nullptr; }
    // Последний запрос.
    const kernel::ListQuery& asked() const { return asked_; }

    void answer() {
        std::size_t from = 0;
        if (asked_.after) {
            const auto number = std::get<std::int64_t>(asked_.after->value);
            while (from < items_.size() && items_[from].number <= number) {
                ++from;
            }
        }
        kernel::ListPage page;
        for (std::size_t i = from; i < items_.size() && page.rows.size() < asked_.limit; ++i) {
            kernel::ListRow row;
            row.id = items_[i].id;
            row.version = items_[i].number;
            const std::string text = "Строка " + std::to_string(items_[i].number);
            row.cells.assign(asked_.fields.size(), kernel::ListCell{kernel::Value(text)});
            page.rows.push_back(std::move(row));
        }
        if (from + page.rows.size() < items_.size()) {
            page.next =
                kernel::ListPosition{std::int64_t{page.rows.back().version}, page.rows.back().id};
        }
        reply(Result<kernel::ListPage>(std::move(page)));
    }

    void answerAll() {
        while (isAsked()) {
            answer();
        }
    }

    void refuse() {
        reply(Result<kernel::ListPage>(std::make_exception_ptr(std::runtime_error("отказ"))));
    }

    std::vector<int> numbers() const {
        std::vector<int> result;
        for (const Item& item : items_) {
            result.push_back(item.number);
        }
        return result;
    }

    int requests = 0;

private:
    struct Item {
        int number;
        kernel::Uuid id;
    };

    void reply(Result<kernel::ListPage> result) {
        // Ответ может сразу вызвать следующий запрос.
        const auto done = std::move(waiting_);
        (*done)(std::move(result));
    }
    void sort() {
        std::sort(items_.begin(), items_.end(),
                  [](const Item& left, const Item& right) { return left.number < right.number; });
    }

    std::vector<Item> items_;
    kernel::ListQuery asked_;
    std::unique_ptr<Callback<kernel::ListPage>> waiting_;
};

} // namespace platform::client::test
