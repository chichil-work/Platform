#pragma once

#include <platform/kernel/FieldType.hpp>
#include <platform/kernel/Value.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <optional>
#include <string>

// Значения в тексте платформы: в журнале изменений и в резервной копии (D-075). Текст не зависит
// от СУБД.
namespace platform::storage::detail {

// nullopt - пустое значение.
std::optional<std::string> valueText(const kernel::Value& value);

// Разбирает текст по виду колонки. StorageError, если текст к нему не подходит или вид - Other.
kernel::Value parseValueText(const std::optional<std::string>& text, ColumnKind kind);
// То же по типу поля: ссылка - Uuid.
kernel::Value parseValueText(const std::optional<std::string>& text, const kernel::FieldType& type);

} // namespace platform::storage::detail
