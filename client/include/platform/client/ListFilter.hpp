#pragma once

#include <platform/kernel/FieldType.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Value.hpp>

#include <optional>
#include <string>
#include <vector>

// Отбор списка (D-097, D-158), без окон (D-145).
namespace platform::client {

// Какие условия предлагать для поля такого вида. Ссылку выбирать пока нечем: только пусто и не
// пусто.
std::vector<kernel::Comparison> comparisonsFor(kernel::FieldKind kind);

// Значение, как его набирает человек: "29.12.2026", "1,5", "да". nullopt - не разобрать. Момент
// времени зависит от часового пояса, его разбирают окна.
std::optional<kernel::Value> parseFilterValue(const kernel::FieldType& type,
                                              const std::string& text);

} // namespace platform::client
