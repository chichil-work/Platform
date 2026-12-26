#pragma once

#include <platform/kernel/Export.hpp>

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace platform::kernel {

// Точное десятичное число для денег и количеств: coefficient / 10^scale.
// Не больше kMaxDigits значащих цифр, scale от 0 до kMaxDigits.
class PLATFORM_KERNEL_EXPORT Decimal {
public:
    static constexpr int kMaxDigits = 18;

    constexpr Decimal() noexcept = default;

    // KernelError, если число или масштаб вне границ.
    explicit Decimal(std::int64_t coefficient, int scale = 0);

    // Принимает "-12.50". Не принимает "+1", ".5", "5.", "1e3", пробелы и запятую.
    static std::optional<Decimal> parse(std::string_view text) noexcept;

    std::int64_t coefficient() const noexcept;
    int scale() const noexcept;

    // Сохраняет масштаб: Decimal(150, 2) -> "1.50".
    std::string toString() const;

    // Половина округляется от нуля: 2.5 -> 3, -2.5 -> -3.
    Decimal rounded(int scale) const;

    Decimal operator-() const;

    // Сравнение по значению: 1.5 == 1.50.
    friend PLATFORM_KERNEL_EXPORT bool operator==(const Decimal& a, const Decimal& b) noexcept;
    friend PLATFORM_KERNEL_EXPORT std::strong_ordering operator<=>(const Decimal& a,
                                                                   const Decimal& b) noexcept;

    // Масштаб результата - больший из двух. KernelError, если результат не помещается.
    friend PLATFORM_KERNEL_EXPORT Decimal operator+(const Decimal& a, const Decimal& b);
    friend PLATFORM_KERNEL_EXPORT Decimal operator-(const Decimal& a, const Decimal& b);

private:
    std::int64_t coefficient_ = 0;
    int scale_ = 0;
};

} // namespace platform::kernel
