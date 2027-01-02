#include <platform/client/PagedList.hpp>
#include <platform/kernel/Uuid.hpp>

#include <exception>
#include <set>
#include <utility>

namespace platform::client {

PagedList::PagedList(kernel::ListQuery query, Fetch fetch, std::function<void()> changed)
    : query_(std::move(query)), fetch_(std::move(fetch)), changed_(std::move(changed)) {}

void PagedList::setQuery(kernel::ListQuery query) {
    query_ = std::move(query);
    ++generation_;
    parts_.clear();
    rows_.clear();
    loading_ = false;
    problem_.clear();
    first_ = 0;
    last_ = 0;
    changed_();
    pump();
}

void PagedList::show(std::size_t first, std::size_t last) {
    first_ = first;
    last_ = last;
    shown_ = true;
    pump();
}

void PagedList::invalidate() {
    ++epoch_;
    for (Part& part : parts_) {
        part.stale = true;
    }
    if (!problem_.empty()) {
        problem_.clear();
        changed_();
    }
    pump();
}

void PagedList::pump() {
    if (!shown_ || loading_ || !problem_.empty()) {
        return;
    }
    if (parts_.empty()) {
        load(0);
        return;
    }
    // Сверху вниз: начало следующей части зависит от прежней.
    std::size_t begin = 0;
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        const std::size_t end = begin + parts_[i].rows.size();
        // Соседние с видимым - тоже: из них видно, не пропала ли строка на стыке.
        if (parts_[i].stale && begin <= last_ + 1 && end >= first_) {
            load(i);
            return;
        }
        begin = end;
    }
    if (last_ + kAhead < rows_.size()) {
        return;
    }
    if (parts_.back().stale) {
        load(parts_.size() - 1);
    } else if (parts_.back().next) {
        load(parts_.size());
    }
}

void PagedList::load(std::size_t index) {
    kernel::ListQuery query = query_;
    query.limit = kPart;
    query.after = index < parts_.size() ? parts_[index].after
                  : index > 0           ? parts_.back().next
                                        : std::nullopt;
    loading_ = true;
    const std::weak_ptr<bool> alive = alive_;
    try {
        fetch_(query, [this, alive, index, generation = generation_,
                       epoch = epoch_](Result<kernel::ListPage> answer) {
            if (alive.expired() || generation != generation_) {
                return;
            }
            loading_ = false;
            try {
                apply(index, answer.get(), epoch != epoch_);
            } catch (const std::exception& error) {
                problem_ = error.what();
            }
            changed_();
            pump();
        });
    } catch (const std::exception& error) {
        loading_ = false;
        problem_ = error.what();
    }
    changed_();
}

void PagedList::apply(std::size_t index, kernel::ListPage page, bool stale) {
    // Строка могла переехать из другой части.
    std::set<kernel::Uuid> fresh;
    for (const kernel::ListRow& row : page.rows) {
        fresh.insert(row.id);
    }
    for (Part& part : parts_) {
        std::erase_if(part.rows,
                      [&fresh](const kernel::ListRow& row) { return fresh.contains(row.id); });
    }
    if (index == parts_.size()) {
        parts_.push_back({parts_.empty() ? std::nullopt : parts_.back().next, {}, {}, false});
    }
    Part& part = parts_[index];
    part.rows = std::move(page.rows);
    part.next = std::move(page.next);
    part.stale = stale;
    if (!part.next) {
        parts_.resize(index + 1);
    } else if (index + 1 < parts_.size() && parts_[index + 1].after != part.next) {
        parts_[index + 1].after = part.next;
        parts_[index + 1].stale = true;
    }
    join();
}

void PagedList::join() {
    rows_.clear();
    for (const Part& part : parts_) {
        rows_.insert(rows_.end(), part.rows.begin(), part.rows.end());
    }
}

} // namespace platform::client
