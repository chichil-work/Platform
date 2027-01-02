#pragma once

#include <platform/client/AsyncConnection.hpp>
#include <platform/kernel/RecordList.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Список записей, каким его держит окно (D-147), без окон (D-145).
namespace platform::client {

// Части по kPart строк. Каждая помнит место, с которого начата, и соседние стыкуются: следующая
// начинается там, где кончилась прежняя. Поэтому после вставок и удалений перечитать можно только
// видимое, без повторов и пропусков.
class PagedList {
public:
    static constexpr std::size_t kPart = 100;
    // Следующая часть запрашивается, когда до конца загруженного остаётся столько строк.
    static constexpr std::size_t kAhead = 50;

    // Отправляет запрос. Callback приходит позже, отдельной задачей. Может бросить.
    using Fetch = std::function<void(const kernel::ListQuery&, Callback<kernel::ListPage>)>;

    // changed зовётся, когда изменились строки, загрузка или problem. after и limit из query не
    // читаются.
    PagedList(kernel::ListQuery query, Fetch fetch, std::function<void()> changed);
    PagedList(const PagedList&) = delete;
    PagedList& operator=(const PagedList&) = delete;

    const kernel::ListQuery& query() const noexcept { return query_; }
    // Другая сортировка или отбор: всё читается заново.
    void setQuery(kernel::ListQuery query);

    // Загруженные строки подряд.
    const std::vector<kernel::ListRow>& rows() const noexcept { return rows_; }
    // Есть хотя бы первая часть.
    bool isLoaded() const noexcept { return !parts_.empty(); }
    bool hasMore() const noexcept { return !parts_.empty() && parts_.back().next.has_value(); }
    bool isLoading() const noexcept { return loading_; }
    // Почему не прочиталось. Пусто - всё в порядке. Пока не пусто, запросов нет.
    const std::string& problem() const noexcept { return problem_; }

    // Что сейчас видно: строки с first по last. Запрашивает то, чего для этого не хватает.
    void show(std::size_t first, std::size_t last);
    // Список не на виду: ничего не запрашивается до следующего show.
    void hide() noexcept { shown_ = false; }
    // Записи могли измениться: все части устарели. Видимые перечитываются сразу, остальные -
    // когда до них дойдут. Забывает и прежний отказ.
    void invalidate();

private:
    struct Part {
        std::optional<kernel::ListPosition> after;
        std::vector<kernel::ListRow> rows;
        std::optional<kernel::ListPosition> next;
        bool stale = false;
    };

    // Отправляет следующий нужный запрос, если сейчас нет другого.
    void pump();
    void load(std::size_t index);
    void apply(std::size_t index, kernel::ListPage page, bool stale);
    void join();

    kernel::ListQuery query_;
    const Fetch fetch_;
    const std::function<void()> changed_;
    std::vector<Part> parts_;
    std::vector<kernel::ListRow> rows_;
    std::size_t first_ = 0;
    std::size_t last_ = 0;
    // Пока не было show или после hide, ничего не запрашивается.
    bool shown_ = false;
    bool loading_ = false;
    std::string problem_;
    // Растёт с setQuery: ответы на прежние запросы не нужны.
    std::uint64_t generation_ = 0;
    // Растёт с invalidate: ответ на запрос, отправленный раньше, уже устарел.
    std::uint64_t epoch_ = 0;
    // Пока жив объект: ответ может прийти после него.
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace platform::client
