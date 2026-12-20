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
        throw StorageError("Значение \"" + text + "\" не подходит к типу");
    }
    return *std::move(value);
}

ColumnKind columnKind(kernel::FieldKind kind) {
    switch (kind) {
    case kernel::FieldKind::Boolean:
        return ColumnKind::Boolean;
    case kernel::FieldKind::Integer:
        return ColumnKind::Integer;
    case kernel::FieldKind::Decimal:
        return ColumnKind::Decimal;
    case kernel::FieldKind::String:
    case kernel::FieldKind::Text:
        return ColumnKind::Text;
    case kernel::FieldKind::Date:
        return ColumnKind::Date;
    case kernel::FieldKind::DateTime:
        return ColumnKind::DateTime;
    case kernel::FieldKind::Reference:
        return ColumnKind::Uuid;
    }
    throw StorageError("Неизвестный тип поля");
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

kernel::Value parseValueText(const std::optional<std::string>& text, ColumnKind kind) {
    if (kind == ColumnKind::Other) {
        throw StorageError("Значение колонки типа, которого нет в платформе, не прочитать");
    }
    if (!text) {
        return {};
    }
    switch (kind) {
    case ColumnKind::Boolean:
        return require(parseBoolean(*text), *text);
    case ColumnKind::Integer:
        return require(parseInteger(*text), *text);
    case ColumnKind::Decimal:
        return require(kernel::Decimal::parse(*text), *text);
    case ColumnKind::String:
    case ColumnKind::Text:
        return *text;
    case ColumnKind::Date:
        return require(kernel::Date::parse(*text), *text);
    case ColumnKind::DateTime:
        return require(kernel::DateTime::parse(*text), *text);
    case ColumnKind::Uuid:
        return require(kernel::Uuid::parse(*text), *text);
    case ColumnKind::Other:
        break;
    }
    throw StorageError("Неизвестный тип колонки");
}

kernel::Value parseValueText(const std::optional<std::string>& text,
                             const kernel::FieldType& type) {
    return parseValueText(text, columnKind(type.kind()));
}

} // namespace platform::storage::detail
