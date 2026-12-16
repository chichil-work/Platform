#pragma once

#include <platform/storage/TableDefinition.hpp>

#include <string>
#include <vector>

namespace platform::storage {

// Строит SQL для конкретной СУБД по описанию таблиц.
class SqlDialect {
public:
    virtual ~SqlDialect() = default;

    // Команды выполняются по порядку в одной транзакции. Таблицы могут ссылаться друг на друга
    // в любом порядке.
    virtual std::vector<std::string>
    createTables(const std::vector<TableDefinition>& tables) const = 0;
};

} // namespace platform::storage
