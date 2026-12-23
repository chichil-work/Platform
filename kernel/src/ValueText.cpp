#include <platform/kernel/Error.hpp>
#include <platform/kernel/ValueText.hpp>

#include <charconv>
#include <cstdint>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

namespace platform::kernel {

namespace {

std::optional<std::int64_t> parseInteger(const std::string& text) noexcept {
    std::int64_t number = 0;
    const char* end = text.data() + text.size();
    const auto [last, error] = std::from_chars(text.data(), end, number);
    if (error != std::errc() || last != end) {
        return std::nullopt;
    }
    return number;
}

std::optional<bool> parseBoolean(const std::string& text) noexcept {
    if (text == "true") {
        return true;
    }
    if (text == "false") {
        return false;
    }
    return std::nullopt;
}

template <typename T> Value require(std::optional<T> value, const std::string& text) {
    if (!value) {
        throw KernelError("Значение \"" + text + "\" не подходит к типу");
    }
    return *std::move(value);
}

} // namespace

std::optional<std::string> valueText(const Value& value) {
    return std::visit(
        [](const auto& item) -> std::optional<std::string> {
            using T = std::decay_t<decltype(item)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                return std::nullopt;
            } else if constexpr (std::is_same_v<T, bool>) {
                return item ? "true" : "false";
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return std::to_string(item);
            } else if constexpr (std::is_same_v<T, std::string>) {
                return item;
            } else {
                // Decimal, Date, DateTime, Uuid.
                return item.toString();
            }
        },
        value);
}

Value parseValueText(const std::optional<std::string>& text, FieldKind kind) {
    if (!text) {
        return {};
    }
    switch (kind) {
    case FieldKind::Boolean:
        return require(parseBoolean(*text), *text);
    case FieldKind::Integer:
        return require(parseInteger(*text), *text);
    case FieldKind::Decimal:
        return require(Decimal::parse(*text), *text);
    case FieldKind::String:
    case FieldKind::Text:
        return *text;
    case FieldKind::Date:
        return require(Date::parse(*text), *text);
    case FieldKind::DateTime:
        return require(DateTime::parse(*text), *text);
    case FieldKind::Reference:
        return require(Uuid::parse(*text), *text);
    }
    throw KernelError("Неизвестный тип поля");
}

Value parseValueText(const std::optional<std::string>& text, const FieldType& type) {
    return parseValueText(text, type.kind());
}

} // namespace platform::kernel
