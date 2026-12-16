#pragma once

#include <platform/kernel/FieldType.hpp>

#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>

namespace platform::kernel {

// Типы C++, которыми представлены непустые значения полей.
template <typename T>
concept FieldCppType = std::same_as<T, bool> || std::same_as<T, std::int64_t> ||
                       std::same_as<T, Decimal> || std::same_as<T, std::string> ||
                       std::same_as<T, Date> || std::same_as<T, DateTime> || std::same_as<T, Uuid>;

// Типизированное имя поля: опечатку в типе значения ловит компилятор.
//   static constexpr FieldKey<Decimal> kPrice{"price"};
template <FieldCppType T> struct FieldKey {
    std::string_view name;
};

// Хранит ли поле такого типа значения T.
template <FieldCppType T> constexpr bool storesType(FieldKind kind) noexcept {
    switch (kind) {
    case FieldKind::Boolean:
        return std::same_as<T, bool>;
    case FieldKind::Integer:
        return std::same_as<T, std::int64_t>;
    case FieldKind::Decimal:
        return std::same_as<T, Decimal>;
    case FieldKind::String:
    case FieldKind::Text:
        return std::same_as<T, std::string>;
    case FieldKind::Date:
        return std::same_as<T, Date>;
    case FieldKind::DateTime:
        return std::same_as<T, DateTime>;
    case FieldKind::Reference:
        return std::same_as<T, Uuid>;
    }
    return false;
}

} // namespace platform::kernel
