#include "ValueText.hpp"

#include "Overloaded.hpp"
#include <platform/storage/StorageError.hpp>

#include <charconv>
#include <cstdint>
#include <system_error>
#include <variant>

namespace platform::storage::detail {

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

template <typename T> kernel::Value require(std::optional<T> value, const std::string& text) {
    if (!value) {
        throw StorageError("Значение в журнале изменений не подходит к типу поля: " + text);
    }
    return *std::move(value);
}

} // namespace

std::optional<std::string> valueText(const kernel::Value& value) {
    using Text = std::optional<std::string>;
    return std::visit(Overloaded{
                          [](std::monostate) { return Text(); },
                          [](bool flag) { return Text(flag ? "true" : "false"); },
                          [](std::int64_t number) { return Text(std::to_string(number)); },
                          [](const std::string& text) { return Text(text); },
                          // Decimal, Date, DateTime, Uuid.
                          [](const auto& other) { return Text(other.toString()); },
                      },
                      value);
}

kernel::Value parseValueText(const std::optional<std::string>& text,
                             const kernel::FieldType& type) {
    if (!text) {
        return {};
    }
    switch (type.kind()) {
    case kernel::FieldKind::Boolean:
        return require(parseBoolean(*text), *text);
    case kernel::FieldKind::Integer:
        return require(parseInteger(*text), *text);
    case kernel::FieldKind::Decimal:
        return require(kernel::Decimal::parse(*text), *text);
    case kernel::FieldKind::String:
    case kernel::FieldKind::Text:
        return *text;
    case kernel::FieldKind::Date:
        return require(kernel::Date::parse(*text), *text);
    case kernel::FieldKind::DateTime:
        return require(kernel::DateTime::parse(*text), *text);
    case kernel::FieldKind::Reference:
        return require(kernel::Uuid::parse(*text), *text);
    }
    throw StorageError("Неизвестный тип поля");
}

} // namespace platform::storage::detail
