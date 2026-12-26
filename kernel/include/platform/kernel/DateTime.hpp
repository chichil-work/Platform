#pragma once

#include <platform/kernel/Export.hpp>

#include <chrono>
#include <compare>
#include <optional>
#include <string>
#include <string_view>

namespace platform::kernel {

// Момент времени в UTC с точностью до микросекунд, годы 0001-9999.
class PLATFORM_KERNEL_EXPORT DateTime {
public:
    using TimePoint = std::chrono::sys_time<std::chrono::microseconds>;

    // 1970-01-01T00:00:00.000000Z
    constexpr DateTime() noexcept = default;

    // KernelError, если год вне 0001-9999.
    explicit DateTime(TimePoint value);

    static DateTime now();

    // Принимает "2026-12-16T10:20:30Z" и то же с дробью от 1 до 6 цифр.
    static std::optional<DateTime> parse(std::string_view text) noexcept;

    TimePoint timePoint() const noexcept;

    // Всегда 6 знаков дроби: "2026-12-16T10:20:30.123456Z".
    std::string toString() const;

    friend auto operator<=>(const DateTime&, const DateTime&) = default;

private:
    TimePoint value_{};
};

} // namespace platform::kernel
