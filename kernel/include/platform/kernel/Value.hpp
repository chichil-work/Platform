#pragma once

#include <platform/kernel/Date.hpp>
#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/Decimal.hpp>
#include <platform/kernel/Uuid.hpp>

#include <cstdint>
#include <string>
#include <variant>

namespace platform::kernel {

// Значение поля. std::monostate - пустое значение (NULL), ссылка на другую запись - это её Uuid.
using Value =
    std::variant<std::monostate, bool, std::int64_t, Decimal, std::string, Date, DateTime, Uuid>;

inline bool isNull(const Value& value) noexcept {
    return std::holds_alternative<std::monostate>(value);
}

} // namespace platform::kernel
