#pragma once

#include <platform/kernel/Value.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/TableDefinition.hpp>
#include <platform/storage/Transaction.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Все строки таблиц в значениях платформы: для резервной копии и восстановления (D-075).
namespace platform::storage {

// Значения строки по порядку колонок TableDefinition.
using ValueRow = std::vector<kernel::Value>;

// Значение в тексте платформы, не зависящем от СУБД: "true", "12.50", "2026-12-16",
// "2026-12-16T10:20:30.123456Z", Uuid. nullopt - пустое значение.
PLATFORM_STORAGE_EXPORT std::optional<std::string> valueToText(const kernel::Value& value);
// StorageError, если текст не подходит к виду колонки или вид - Other.
PLATFORM_STORAGE_EXPORT kernel::Value valueFromText(const std::optional<std::string>& text,
                                                    ColumnKind kind);

// StorageError, если у таблицы есть колонка типа, которого нет в платформе: её значения не
// перенести в другую базу.
PLATFORM_STORAGE_EXPORT void requireKnownColumns(const TableDefinition& table);

// Все строки таблицы частями не больше batchSize, по возрастанию первичного ключа, без него - всех
// колонок. table - как её прочитал Transaction::readTables(). Для согласованной копии всех таблиц -
// в Connection::beginSnapshot().
PLATFORM_STORAGE_EXPORT void
readTableRows(Transaction& transaction, const SqlDialect& dialect, const TableDefinition& table,
              std::size_t batchSize,
              const std::function<void(const std::vector<ValueRow>&)>& consume);

// Добавляет строки. Ссылки проверяются в конце транзакции или в checkReferences(), поэтому
// таблицы можно заполнять в любом порядке.
PLATFORM_STORAGE_EXPORT void insertTableRows(Transaction& transaction, const SqlDialect& dialect,
                                             const TableDefinition& table,
                                             const std::vector<ValueRow>& rows);

} // namespace platform::storage
