#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// Внутренние функции Date и DateTime, в публичный API не входят.
namespace platform::kernel::detail {

// Число из одних цифр или -1. Вызывать не больше чем с 6 цифрами, тогда int не переполняется.
constexpr int readNumber(std::string_view digits) noexcept {
    int result = 0;
    for (const char symbol : digits) {
        if (symbol < '0' || symbol > '9') {
            return -1;
        }
        result = result * 10 + (symbol - '0');
    }
    return result;
}

// Дописывает число, дополняя его нулями слева до width знаков.
inline void appendPadded(std::string& text, std::int64_t value, std::size_t width) {
    const std::string digits = std::to_string(value);
    if (digits.size() < width) {
        text.append(width - digits.size(), '0');
    }
    text += digits;
}

} // namespace platform::kernel::detail
