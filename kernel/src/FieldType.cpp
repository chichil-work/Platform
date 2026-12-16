#include <platform/kernel/Error.hpp>
#include <platform/kernel/FieldType.hpp>
#include <platform/kernel/RecordDescriptor.hpp>

#include <cstdint>
#include <string_view>
#include <utility>

namespace platform::kernel {

namespace {

constexpr std::size_t kMaxStringLength = 10'000;

// Число символов Unicode или пусто, если это не корректный UTF-8 либо есть нулевой байт:
// PostgreSQL такой текст не принимает.
std::optional<std::size_t> countCharacters(std::string_view text) noexcept {
    std::size_t count = 0;
    std::size_t position = 0;
    while (position < text.size()) {
        const std::uint32_t lead = static_cast<unsigned char>(text[position]);
        std::size_t length = 0;
        std::uint32_t codePoint = 0;
        std::uint32_t smallest = 0;
        if (lead < 0x80) {
            length = 1;
            codePoint = lead;
            smallest = 1;
        } else if ((lead & 0xE0U) == 0xC0) {
            length = 2;
            codePoint = lead & 0x1FU;
            smallest = 0x80;
        } else if ((lead & 0xF0U) == 0xE0) {
            length = 3;
            codePoint = lead & 0x0FU;
            smallest = 0x800;
        } else if ((lead & 0xF8U) == 0xF0) {
            length = 4;
            codePoint = lead & 0x07U;
            smallest = 0x10000;
        } else {
            return std::nullopt;
        }

        if (text.size() - position < length) {
            return std::nullopt;
        }
        for (std::size_t i = 1; i < length; ++i) {
            const std::uint32_t next = static_cast<unsigned char>(text[position + i]);
            if ((next & 0xC0U) != 0x80) {
                return std::nullopt;
            }
            codePoint = (codePoint << 6U) | (next & 0x3FU);
        }

        const bool isSurrogate = codePoint >= 0xD800 && codePoint <= 0xDFFF;
        if (codePoint < smallest || codePoint > 0x10FFFF || isSurrogate) {
            return std::nullopt;
        }
        position += length;
        ++count;
    }
    return count;
}

int countWholeDigits(const Decimal& value) noexcept {
    std::int64_t whole = value.coefficient();
    for (int i = 0; i < value.scale(); ++i) {
        whole /= 10;
    }
    int digits = 0;
    while (whole != 0) {
        whole /= 10;
        ++digits;
    }
    return digits;
}

std::optional<std::string> checkDecimal(const Decimal& value, int precision, int scale) {
    if (value.scale() > scale) {
        return "число " + value.toString() + ": знаков после точки больше " + std::to_string(scale);
    }
    if (countWholeDigits(value) > precision - scale) {
        return "число " + value.toString() + ": цифр в целой части больше " +
               std::to_string(precision - scale);
    }
    return std::nullopt;
}

// maxLength 0 - без ограничения.
std::optional<std::string> checkString(const std::string& value, std::size_t maxLength) {
    const std::optional<std::size_t> length = countCharacters(value);
    if (!length) {
        return "текст не в UTF-8 или содержит нулевой байт";
    }
    if (maxLength != 0 && *length > maxLength) {
        return "длина текста " + std::to_string(*length) + ", допустимо не больше " +
               std::to_string(maxLength);
    }
    return std::nullopt;
}

template <typename T>
std::optional<std::string> checkAlternative(const Value& value, const char* expected) {
    if (std::holds_alternative<T>(value)) {
        return std::nullopt;
    }
    return std::string("неверный тип значения, ожидается ") + expected;
}

} // namespace

FieldType::FieldType(FieldKind kind) noexcept : kind_(kind) {}

FieldType FieldType::boolean() {
    return FieldType(FieldKind::Boolean);
}

FieldType FieldType::integer() {
    return FieldType(FieldKind::Integer);
}

FieldType FieldType::decimal(int precision, int scale) {
    if (precision < 1 || precision > Decimal::kMaxDigits || scale < 0 || scale > precision) {
        throw KernelError("FieldType: неверные границы decimal(" + std::to_string(precision) +
                          ", " + std::to_string(scale) + ")");
    }
    FieldType type(FieldKind::Decimal);
    type.precision_ = precision;
    type.scale_ = scale;
    return type;
}

FieldType FieldType::string(std::size_t maxLength) {
    if (maxLength < 1 || maxLength > kMaxStringLength) {
        throw KernelError("FieldType: длина строки должна быть от 1 до 10000");
    }
    FieldType type(FieldKind::String);
    type.maxLength_ = maxLength;
    return type;
}

FieldType FieldType::text() {
    return FieldType(FieldKind::Text);
}

FieldType FieldType::date() {
    return FieldType(FieldKind::Date);
}

FieldType FieldType::dateTime() {
    return FieldType(FieldKind::DateTime);
}

FieldType FieldType::reference(std::string targetRecord) {
    if (!isValidName(targetRecord)) {
        throw KernelError("FieldType: неверное имя Record в ссылке: \"" + targetRecord + "\"");
    }
    FieldType type(FieldKind::Reference);
    type.targetRecord_ = std::move(targetRecord);
    return type;
}

FieldKind FieldType::kind() const noexcept {
    return kind_;
}

int FieldType::precision() const noexcept {
    return precision_;
}

int FieldType::scale() const noexcept {
    return scale_;
}

std::size_t FieldType::maxLength() const noexcept {
    return maxLength_;
}

const std::string& FieldType::targetRecord() const noexcept {
    return targetRecord_;
}

std::optional<std::string> FieldType::check(const Value& value) const {
    if (isNull(value)) {
        return std::nullopt;
    }

    switch (kind_) {
    case FieldKind::Boolean:
        return checkAlternative<bool>(value, "да/нет");
    case FieldKind::Integer:
        return checkAlternative<std::int64_t>(value, "целое число");
    case FieldKind::Decimal:
        if (const auto* number = std::get_if<Decimal>(&value)) {
            return checkDecimal(*number, precision_, scale_);
        }
        return checkAlternative<Decimal>(value, "десятичное число");
    case FieldKind::String:
    case FieldKind::Text:
        if (const auto* text = std::get_if<std::string>(&value)) {
            return checkString(*text, maxLength_);
        }
        return checkAlternative<std::string>(value, "текст");
    case FieldKind::Date:
        return checkAlternative<Date>(value, "дата");
    case FieldKind::DateTime:
        return checkAlternative<DateTime>(value, "дата и время");
    case FieldKind::Reference:
        if (const auto* id = std::get_if<Uuid>(&value); id != nullptr && id->isNil()) {
            return "нулевой id в ссылке, для отсутствия ссылки нужно пустое значение";
        }
        return checkAlternative<Uuid>(value, "ссылка");
    }
    return "неизвестный тип поля";
}

} // namespace platform::kernel
