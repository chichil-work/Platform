#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/FieldType.hpp>
#include <platform/kernel/Value.hpp>

#include <optional>
#include <string>

// Значения в тексте платформы: так они записаны в журнале изменений и в резервной копии (D-075)
// и так их пишет консольный клиент. Текст не зависит от СУБД, и менять его нельзя: им уже
// записаны данные.
namespace platform::kernel {

// nullopt - пустое значение.
PLATFORM_KERNEL_EXPORT std::optional<std::string> valueText(const Value& value);

// Разбирает то, что пишет valueText, по виду типа; nullopt - пустое значение. Ограничения типа
// (длина, точность) не проверяются. KernelError, если текст не подходит к виду.
PLATFORM_KERNEL_EXPORT Value parseValueText(const std::optional<std::string>& text, FieldKind kind);
PLATFORM_KERNEL_EXPORT Value parseValueText(const std::optional<std::string>& text,
                                            const FieldType& type);

} // namespace platform::kernel
