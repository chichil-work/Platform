#include "DateTimeText.hpp"
#include <platform/kernel/Date.hpp>
#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/Error.hpp>

namespace platform::kernel {

namespace {

constexpr std::size_t kMaxFractionDigits = 6;

// Длина "YYYY-MM-DD" и "YYYY-MM-DDTHH:MM:SS".
constexpr std::size_t kDateLength = 10;
constexpr std::size_t kSecondsLength = 19;

constexpr DateTime::TimePoint kMinimum =
    std::chrono::sys_days{std::chrono::year{1} / std::chrono::January / 1};
constexpr DateTime::TimePoint kEnd =
    std::chrono::sys_days{std::chrono::year{10000} / std::chrono::January / 1};

} // namespace

DateTime::DateTime(TimePoint value) : value_(value) {
    if (value < kMinimum || value >= kEnd) {
        throw KernelError("DateTime: год должен быть от 0001 до 9999");
    }
}

DateTime DateTime::now() {
    return DateTime(
        std::chrono::floor<std::chrono::microseconds>(std::chrono::system_clock::now()));
}

std::optional<DateTime> DateTime::parse(std::string_view text) noexcept {
    if (text.size() <= kSecondsLength || !text.ends_with('Z')) {
        return std::nullopt;
    }
    if (text[10] != 'T' || text[13] != ':' || text[16] != ':') {
        return std::nullopt;
    }

    const std::optional<Date> date = Date::parse(text.substr(0, kDateLength));
    const int hour = detail::readNumber(text.substr(11, 2));
    const int minute = detail::readNumber(text.substr(14, 2));
    const int second = detail::readNumber(text.substr(17, 2));
    if (!date || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) {
        return std::nullopt;
    }

    // Между секундами и 'Z': пусто или точка с цифрами.
    std::string_view fraction = text.substr(kSecondsLength, text.size() - kSecondsLength - 1);
    int microseconds = 0;
    if (!fraction.empty()) {
        if (fraction.front() != '.') {
            return std::nullopt;
        }
        fraction.remove_prefix(1);
        if (fraction.empty() || fraction.size() > kMaxFractionDigits) {
            return std::nullopt;
        }
        microseconds = detail::readNumber(fraction);
        if (microseconds < 0) {
            return std::nullopt;
        }
        for (std::size_t i = fraction.size(); i < kMaxFractionDigits; ++i) {
            microseconds *= 10;
        }
    }

    // Сразу в микросекундах: стандарт обещает для минут только 29 бит, и у MSVC сумма дней и минут
    // к 9999 году переполняется.
    return DateTime(TimePoint{date->sysDays()} + std::chrono::hours{hour} +
                    std::chrono::minutes{minute} + std::chrono::seconds{second} +
                    std::chrono::microseconds{microseconds});
}

DateTime::TimePoint DateTime::timePoint() const noexcept {
    return value_;
}

std::string DateTime::toString() const {
    const auto days = std::chrono::floor<std::chrono::days>(value_);
    const std::chrono::hh_mm_ss time{value_ - days};

    std::string text = Date(days).toString();
    text += 'T';
    detail::appendPadded(text, time.hours().count(), 2);
    text += ':';
    detail::appendPadded(text, time.minutes().count(), 2);
    text += ':';
    detail::appendPadded(text, time.seconds().count(), 2);
    text += '.';
    detail::appendPadded(text, time.subseconds().count(), kMaxFractionDigits);
    text += 'Z';
    return text;
}

} // namespace platform::kernel
