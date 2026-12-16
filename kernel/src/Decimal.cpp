#include <platform/kernel/Decimal.hpp>
#include <platform/kernel/Error.hpp>

#include <algorithm>
#include <array>
#include <cstddef>

namespace platform::kernel {

namespace {

constexpr std::array<std::int64_t, Decimal::kMaxDigits + 1> makePowersOfTen() noexcept {
    std::array<std::int64_t, Decimal::kMaxDigits + 1> powers{};
    std::int64_t power = 1;
    for (std::size_t i = 0; i < powers.size(); ++i) {
        powers[i] = power;
        if (i + 1 < powers.size()) {
            power *= 10;
        }
    }
    return powers;
}

constexpr auto kPowersOfTen = makePowersOfTen();

// Модуль коэффициента всегда строго меньше этого числа.
constexpr std::int64_t kCoefficientLimit = kPowersOfTen.back();

constexpr std::int64_t powerOfTen(int exponent) noexcept {
    return kPowersOfTen[static_cast<std::size_t>(exponent)];
}

constexpr std::int64_t magnitude(std::int64_t value) noexcept {
    return value < 0 ? -value : value;
}

constexpr bool isValidScale(int scale) noexcept {
    return scale >= 0 && scale <= Decimal::kMaxDigits;
}

constexpr bool isDigit(char symbol) noexcept {
    return symbol >= '0' && symbol <= '9';
}

} // namespace

Decimal::Decimal(std::int64_t coefficient, int scale) : coefficient_(coefficient), scale_(scale) {
    if (coefficient <= -kCoefficientLimit || coefficient >= kCoefficientLimit) {
        throw KernelError("Decimal: больше 18 значащих цифр");
    }
    if (!isValidScale(scale)) {
        throw KernelError("Decimal: масштаб должен быть от 0 до 18");
    }
}

std::optional<Decimal> Decimal::parse(std::string_view text) noexcept {
    const bool negative = text.starts_with('-');
    if (negative) {
        text.remove_prefix(1);
    }

    const std::size_t point = text.find('.');
    const bool hasPoint = point != std::string_view::npos;
    const std::string_view whole = text.substr(0, point);
    const std::string_view fraction = hasPoint ? text.substr(point + 1) : std::string_view{};
    if (whole.empty() || (hasPoint && fraction.empty()) ||
        fraction.size() > static_cast<std::size_t>(kMaxDigits)) {
        return std::nullopt;
    }

    std::int64_t coefficient = 0;
    for (const std::string_view part : {whole, fraction}) {
        for (const char symbol : part) {
            // Ещё одна цифра вывела бы число за предел.
            if (!isDigit(symbol) || coefficient >= kCoefficientLimit / 10) {
                return std::nullopt;
            }
            coefficient = coefficient * 10 + (symbol - '0');
        }
    }
    return Decimal(negative ? -coefficient : coefficient, static_cast<int>(fraction.size()));
}

std::int64_t Decimal::coefficient() const noexcept {
    return coefficient_;
}

int Decimal::scale() const noexcept {
    return scale_;
}

std::string Decimal::toString() const {
    std::string text = std::to_string(magnitude(coefficient_));
    const auto fractionDigits = static_cast<std::size_t>(scale_);
    if (fractionDigits > 0) {
        if (text.size() <= fractionDigits) {
            text.insert(0, fractionDigits + 1 - text.size(), '0');
        }
        text.insert(text.size() - fractionDigits, 1, '.');
    }
    if (coefficient_ < 0) {
        text.insert(0, 1, '-');
    }
    return text;
}

Decimal Decimal::rounded(int scale) const {
    if (!isValidScale(scale)) {
        throw KernelError("Decimal: масштаб должен быть от 0 до 18");
    }

    if (scale >= scale_) {
        const std::int64_t multiplier = powerOfTen(scale - scale_);
        if (magnitude(coefficient_) > (kCoefficientLimit - 1) / multiplier) {
            throw KernelError("Decimal: число " + toString() + " не помещается в масштаб " +
                              std::to_string(scale));
        }
        return Decimal(coefficient_ * multiplier, scale);
    }

    const std::int64_t divisor = powerOfTen(scale_ - scale);
    std::int64_t quotient = coefficient_ / divisor;
    const std::int64_t remainder = coefficient_ % divisor;
    if (magnitude(remainder) * 2 >= divisor) {
        quotient += coefficient_ < 0 ? -1 : 1;
    }
    return Decimal(quotient, scale);
}

Decimal Decimal::operator-() const {
    return Decimal(-coefficient_, scale_);
}

bool operator==(const Decimal& a, const Decimal& b) noexcept {
    return (a <=> b) == std::strong_ordering::equal;
}

std::strong_ordering operator<=>(const Decimal& a, const Decimal& b) noexcept {
    const std::int64_t powerA = powerOfTen(a.scale_);
    const std::int64_t powerB = powerOfTen(b.scale_);
    const auto whole = a.coefficient_ / powerA <=> b.coefficient_ / powerB;
    if (whole != std::strong_ordering::equal) {
        return whole;
    }
    // Остаток меньше 10^scale, поэтому приведённая к 18 знакам дробь не переполняется.
    const std::int64_t fractionA =
        a.coefficient_ % powerA * powerOfTen(Decimal::kMaxDigits - a.scale_);
    const std::int64_t fractionB =
        b.coefficient_ % powerB * powerOfTen(Decimal::kMaxDigits - b.scale_);
    return fractionA <=> fractionB;
}

Decimal operator+(const Decimal& a, const Decimal& b) {
    const int scale = std::max(a.scale_, b.scale_);
    // Сумма двух чисел меньше 10^18 помещается в int64_t, предел проверит конструктор.
    return Decimal(a.rounded(scale).coefficient_ + b.rounded(scale).coefficient_, scale);
}

Decimal operator-(const Decimal& a, const Decimal& b) {
    return a + (-b);
}

} // namespace platform::kernel
