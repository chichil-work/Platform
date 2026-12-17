#pragma once

#include <platform/storage/TableDefinition.hpp>

#include <string>

namespace platform::storage::detail {

// Тип так, как он записывается в коде после "FieldType::": decimal(10, 3), reference("trade_unit").
std::string fieldTypeText(const ColumnDefinition& column);
// Тип и свойства колонки для сообщений: "reference(\"trade_unit\"), с индексом".
std::string describeColumn(const ColumnDefinition& column);

} // namespace platform::storage::detail
