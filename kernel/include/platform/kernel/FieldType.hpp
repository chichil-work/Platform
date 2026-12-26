#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/Value.hpp>

#include <cstddef>
#include <optional>
#include <string>

namespace platform::kernel {

enum class FieldKind { Boolean, Integer, Decimal, String, Text, Date, DateTime, Reference };

// Тип поля Record вместе с его ограничениями. Фабрики бросают KernelError на неверные параметры.
class PLATFORM_KERNEL_EXPORT FieldType {
public:
    static FieldType boolean();
    static FieldType integer();
    // 1 <= precision <= 18, 0 <= scale <= precision
    static FieldType decimal(int precision, int scale);
    // 1 <= maxLength <= 10000, в символах Unicode
    static FieldType string(std::size_t maxLength);
    // Строка без ограничения длины.
    static FieldType text();
    // Дата без времени.
    static FieldType date();
    // Момент времени в UTC.
    static FieldType dateTime();
    // Ссылка на запись другого Record.
    static FieldType reference(std::string targetRecord);

    FieldKind kind() const noexcept;

    // Для других типов возвращают 0 и пустую строку.
    int precision() const noexcept;
    int scale() const noexcept;
    std::size_t maxLength() const noexcept;
    const std::string& targetRecord() const noexcept;

    // Текст ошибки, если значение не подходит типу. Пустое значение подходит любому типу.
    std::optional<std::string> check(const Value& value) const;

    friend bool operator==(const FieldType&, const FieldType&) = default;

private:
    explicit FieldType(FieldKind kind) noexcept;

    FieldKind kind_;
    int precision_ = 0;
    int scale_ = 0;
    std::size_t maxLength_ = 0;
    std::string targetRecord_;
};

} // namespace platform::kernel
