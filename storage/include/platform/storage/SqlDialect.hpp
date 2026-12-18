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

// Как значение колонки переводится в другой тип.
struct Conversion {
    // Выражение SQL: значение в новом типе или NULL, если оно не переводится. Ошибок не даёт.
    std::string value;
    // Условие SQL для непустого значения: оно изменится или станет пустым.
    std::string changed;
};

// Строит SQL для конкретной СУБД. Команды выполняются по порядку в одной транзакции.
class SqlDialect {
public:
    virtual ~SqlDialect() = default;

    virtual DatabaseEngine engine() const noexcept = 0;

    // Таблицы могут ссылаться друг на друга в любом порядке.
    virtual std::vector<std::string>
    createTables(const std::vector<TableDefinition>& tables) const = 0;
    // Первичный ключ, индексы и внешние ключи переименовываются вместе с таблицей: старые имена
    // освобождаются. actual - таблица, как её прочитал Transaction::readTables().
    virtual std::vector<std::string> renameTable(const TableDefinition& actual,
                                                 const std::string& newName) const = 0;
    // Таблицы могут ссылаться друг на друга. На них не должны ссылаться другие таблицы.
    virtual std::vector<std::string> dropTables(const std::vector<std::string>& tables) const = 0;

    virtual std::vector<std::string> addColumn(const std::string& table,
                                               const ColumnDefinition& column) const = 0;
    // Индекс и внешний ключ колонки переименовываются вместе с ней.
    virtual std::vector<std::string> renameColumn(const std::string& table,
                                                  const std::string& column,
                                                  const std::string& newName) const = 0;
    // value - Conversion::value для этой колонки; nullopt - колонка станет пустой.
    // Индекс и внешний ключ должны быть сняты заранее.
    virtual std::vector<std::string>
    changeColumnType(const std::string& table, const std::string& column, const ColumnType& type,
                     const std::optional<std::string>& value) const = 0;
    virtual std::vector<std::string> dropNotNull(const std::string& table,
                                                 const std::string& column) const = 0;
    virtual std::vector<std::string> dropColumn(const std::string& table,
                                                const std::string& column) const = 0;
    // Индекс и внешний ключ одной колонки. Снятие того, чего нет, ничего не делает.
    virtual std::vector<std::string> createIndex(const std::string& table,
                                                 const ColumnDefinition& column) const = 0;
    virtual std::vector<std::string> dropIndex(const std::string& table,
                                               const std::string& column) const = 0;
    virtual std::vector<std::string> addReference(const std::string& table,
                                                  const ColumnDefinition& column) const = 0;
    virtual std::vector<std::string> dropReference(const std::string& table,
                                                   const std::string& column) const = 0;
    // Перевод значений колонки из типа from в тип to (D-052). nullopt - значения этой пары типов
    // не переводятся.
    virtual std::optional<Conversion> conversion(const std::string& column, const ColumnType& from,
                                                 const ColumnType& to) const = 0;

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
