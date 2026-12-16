#include "DateTimeText.hpp"
#include <platform/kernel/Date.hpp>
#include <platform/kernel/Error.hpp>

namespace platform::kernel {

namespace {

// Длина "YYYY-MM-DD".
constexpr std::size_t kTextLength = 10;

bool isSupported(std::chrono::year_month_day value) noexcept {
    return value.ok() && value.year() >= std::chrono::year{1} &&
           value.year() <= std::chrono::year{9999};
}

} // namespace

Date::Date(std::chrono::year_month_day value) : value_(value) {
    if (!isSupported(value)) {
        throw KernelError("Date: такой даты нет или год вне 0001-9999");
    }
}

std::optional<Date> Date::parse(std::string_view text) noexcept {
    if (text.size() != kTextLength || text[4] != '-' || text[7] != '-') {
        return std::nullopt;
    }

    const int year = detail::readNumber(text.substr(0, 4));
    const int month = detail::readNumber(text.substr(5, 2));
    const int day = detail::readNumber(text.substr(8, 2));
    if (year < 0 || month < 0 || day < 0) {
        return std::nullopt;
    }

    const std::chrono::year_month_day value{std::chrono::year{year},
                                            std::chrono::month{static_cast<unsigned>(month)},
                                            std::chrono::day{static_cast<unsigned>(day)}};
    if (!isSupported(value)) {
        return std::nullopt;
    }
    return Date(value);
}

std::chrono::year_month_day Date::yearMonthDay() const noexcept {
    return value_;
}

std::chrono::sys_days Date::sysDays() const noexcept {
    return value_;
}

std::string Date::toString() const {
    std::string text;
    detail::appendPadded(text, static_cast<int>(value_.year()), 4);
    text += '-';
    detail::appendPadded(text, static_cast<unsigned>(value_.month()), 2);
    text += '-';
    detail::appendPadded(text, static_cast<unsigned>(value_.day()), 2);
    return text;
}

} // namespace platform::kernel
