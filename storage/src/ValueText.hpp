#pragma once

#include <platform/kernel/FieldType.hpp>
#include <platform/kernel/Value.hpp>

#include <optional>
#include <string>

// Значения полей в журнале изменений. Текст не зависит от СУБД.
namespace platform::storage::detail {

// nullopt - пустое значение.
std::optional<std::string> valueText(const kernel::Value& value);

// Разбирает текст по типу поля. StorageError, если текст к типу не подходит.
kernel::Value parseValueText(const std::optional<std::string>& text, const kernel::FieldType& type);

} // namespace platform::storage::detail
