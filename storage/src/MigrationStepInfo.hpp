#pragma once

#include <platform/storage/Migration.hpp>

#include <string>

namespace platform::storage::detail {

// Постоянное имя шага: "trade/0002".
std::string stepId(const std::string& module, int number);

// Меняется вместе с операциями шага. Из ExecuteSql учитывается только вариант для engine: тогда
// в старые шаги можно добавить SQL для новой СУБД, не нарушив журналы существующих баз.
std::string stepChecksum(const MigrationStep& step, DatabaseEngine engine);

// nullptr, если варианта для СУБД нет.
const std::string* findSql(const ExecuteSql& operation, DatabaseEngine engine) noexcept;

} // namespace platform::storage::detail
