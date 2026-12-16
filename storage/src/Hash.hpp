#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace platform::storage::detail {

// 16 шестнадцатеричных цифр FNV-1a. Хранится в базах, поэтому меняться не должен никогда.
inline std::string hashOf(std::string_view text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char symbol : text) {
        hash ^= static_cast<unsigned char>(symbol);
        hash *= 1099511628211ULL;
    }
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string result;
    for (int shift = 60; shift >= 0; shift -= 4) {
        result += kDigits[(hash >> static_cast<unsigned>(shift)) & 0xFU];
    }
    return result;
}

} // namespace platform::storage::detail
