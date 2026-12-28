#include "CatalogPages.hpp"

#include "ConsoleInput.hpp"

#include <algorithm>
#include <ostream>
#include <utility>

namespace platform::client {

namespace {

constexpr std::size_t kPageRows = 20;

// Сколько места текст в UTF-8 занимает на экране.
std::size_t width(const std::string& text) {
    return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char symbol) {
        return (static_cast<unsigned char>(symbol) & 0xC0U) != 0x80U;
    }));
}

} // namespace

CatalogPages::CatalogPages(std::vector<CatalogItem> items) : items_(std::move(items)) {}

void CatalogPages::printNext(std::ostream& output) {
    if (shown_ == items_.size()) {
        throw UsageError("Это были все картотеки");
    }
    const bool first = shown_ == 0;
    if (first && items_.size() > kPageRows) {
        printSections(output);
    }
    const std::size_t start = shown_;
    shown_ = std::min(items_.size(), start + kPageRows);
    std::size_t widest = 0;
    for (std::size_t i = start; i < shown_; ++i) {
        widest = std::max(widest, width(items_[i].title));
    }
    const std::size_t digits = std::to_string(shown_).size();
    for (std::size_t i = start; i < shown_; ++i) {
        const CatalogItem& item = items_[i];
        if (i == start || item.section != items_[i - 1].section) {
            output << item.section << '\n';
        }
        const std::string number = std::to_string(i + 1);
        output << std::string(2 + digits - number.size(), ' ') << number << ". " << item.title;
        if (item.title != item.record) {
            output << std::string(widest - width(item.title) + 2, ' ') << item.record;
        }
        output << '\n';
    }
    if (first) {
        output << "Открыть - list НОМЕР, новая запись - new НОМЕР\n";
    }
    if (shown_ < items_.size()) {
        output << "Показано " << shown_ << " из " << items_.size()
               << ". Дальше - more, найти - list ~ТЕКСТ\n";
    }
}

const std::string& CatalogPages::record(const std::string& number) const {
    if (shown_ == 0) {
        throw UsageError("Сначала list: номер берётся из показанного каталога");
    }
    return items_[parseNumber(number, shown_) - 1].record;
}

void CatalogPages::printSections(std::ostream& output) const {
    output << "Разделы:";
    for (std::size_t i = 0; i < items_.size();) {
        const std::size_t start = i;
        while (i < items_.size() && items_[i].section == items_[start].section) {
            ++i;
        }
        output << (start == 0 ? " " : ", ") << items_[start].section << " - " << i - start;
    }
    output << ". Открыть раздел - list ~РАЗДЕЛ\n";
}

} // namespace platform::client
