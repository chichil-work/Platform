#pragma once

#include <platform/storage/DatabaseEngine.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <string>
#include <vector>

namespace platform::storage {

// Строит SQL для конкретной СУБД. Команды выполняются по порядку в одной транзакции.
class SqlDialect {
public:
    virtual ~SqlDialect() = default;

    virtual DatabaseEngine engine() const noexcept = 0;

    // Таблицы могут ссылаться друг на друга в любом порядке.
    virtual std::vector<std::string>
    createTables(const std::vector<TableDefinition>& tables) const = 0;
    // Не удалит таблицу, на которую ссылаются другие.
    virtual std::vector<std::string> dropTable(const std::string& table) const = 0;

    virtual std::vector<std::string> addColumn(const std::string& table,
                                               const ColumnDefinition& column) const = 0;
    // Индекс и внешний ключ колонки переименовываются вместе с ней.
    virtual std::vector<std::string> renameColumn(const std::string& table,
                                                  const std::string& column,
                                                  const std::string& newName) const = 0;
    virtual std::vector<std::string> changeColumnType(const std::string& table,
                                                      const std::string& column,
                                                      const ColumnType& type) const = 0;
    virtual std::vector<std::string> dropColumn(const std::string& table,
                                                const std::string& column) const = 0;
};

} // namespace platform::storage
