#pragma once

#include <platform/kernel/Value.hpp>
#include <platform/storage/DatabaseEngine.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <optional>
#include <string>
#include <vector>

namespace platform::storage {

enum class RowLock {
    None,
    // Другие транзакции, которые хотят изменить строку, ждут конца этой. Тех, кто только
    // ссылается на неё, блокировка не задерживает.
    ForUpdate
};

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

    // Запросы к записям. В комментарии - порядок параметров.
    // Значения columns.
    virtual std::string insertRow(const std::string& table,
                                  const std::vector<std::string>& columns) const = 0;
    // Значения columns, затем id строки.
    virtual std::string updateRow(const std::string& table,
                                  const std::vector<std::string>& columns) const = 0;
    // id строки.
    virtual std::string deleteRow(const std::string& table) const = 0;
    // id записи.
    virtual std::string selectRecord(const std::string& table,
                                     const std::vector<std::string>& columns,
                                     RowLock lock) const = 0;
    // Строки табличной части по порядку. id записи-владельца.
    virtual std::string selectPartRows(const std::string& table,
                                       const std::vector<std::string>& columns) const = 0;

    // Журнал изменений. Параметры обоих запросов: имя Record, id записи, наименьшая версия.
    // Сохранения по возрастанию версии. Колонки: version, commit_id, changed_by, changed_at.
    virtual std::string selectChanges() const = 0;
    // Изменённые значения тех же сохранений по возрастанию версии.
    // Колонки: version, table_name, row_id, column_name, old_value, new_value.
    virtual std::string selectChangeValues() const = 0;

    // Значение параметра запроса. nullopt - NULL.
    virtual std::optional<std::string> toText(const kernel::Value& value) const = 0;
    // Значение колонки из результата запроса. StorageError, если текст не подходит к типу.
    virtual kernel::Value fromText(const std::optional<std::string>& text,
                                   ColumnKind kind) const = 0;
};

} // namespace platform::storage
