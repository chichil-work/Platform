#pragma once

#include <platform/kernel/FieldType.hpp>
#include <platform/kernel/Value.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <optional>
#include <string>

// Разбор текста платформы (kernel/ValueText.hpp) из журнала изменений и резервной копии. Ошибки
// здесь - StorageError: испорчены данные в хранилище. Вызывать с именем detail::, без него вариант
// с FieldType спутается с одноимённым из kernel.
namespace platform::storage::detail {

// Разбирает текст по виду колонки. StorageError, если текст к нему не подходит или вид - Other.
kernel::Value parseValueText(const std::optional<std::string>& text, ColumnKind kind);
// То же по типу поля: ссылка - Uuid.
kernel::Value parseValueText(const std::optional<std::string>& text, const kernel::FieldType& type);

} // namespace platform::storage::detail
