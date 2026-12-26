#pragma once

#include <platform/kernel/Export.hpp>

#include <chrono>
#include <compare>
#include <optional>
#include <string>
#include <string_view>

namespace platform::kernel {

// Календарная дата без времени и часового пояса, годы 0001-9999: дата документа, срок годности.
// Функции "сегодня" нет намеренно: ответ зависит от часового пояса пользователя.
class PLATFORM_KERNEL_EXPORT Date {
public:
    // 1970-01-01
    constexpr Date() noexcept = default;

    // KernelError, если такой даты нет или год вне 0001-9999.
    // Принимает и std::chrono::sys_days: Date(date.sysDays() + std::chrono::days{30}).
    explicit Date(std::chrono::year_month_day value);

    // Принимает только "2026-12-16".
    static std::optional<Date> parse(std::string_view text) noexcept;

    std::chrono::year_month_day yearMonthDay() const noexcept;
    std::chrono::sys_days sysDays() const noexcept;
    std::string toString() const;

    friend auto operator<=>(const Date&, const Date&) = default;

private:
    std::chrono::year_month_day value_{std::chrono::year{1970}, std::chrono::January,
                                       std::chrono::day{1}};
};

} // namespace platform::kernel
