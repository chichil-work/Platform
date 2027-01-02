#pragma once

#include <platform/kernel/Value.hpp>

#include <QString>
#include <optional>

// Значения, как их видит человек. Консоль и журнал пишут иначе (kernel::valueText).
namespace platform::ui {

// Даты - "29.12.2026", моменты - в местном времени, дробная часть - через запятую, "Да" и "Нет".
// Пустое значение - пустая строка.
QString shownValue(const kernel::Value& value);

// Местные дата и время "29.12.2026 10:14" или одна дата. nullopt - не разобрать.
std::optional<kernel::Value> parseLocalTime(const QString& text);

} // namespace platform::ui
