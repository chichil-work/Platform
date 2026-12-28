#pragma once

#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Value.hpp>
#include <platform/storage/DatabaseEngine.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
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

// Перенос значений колонки column в поле field той же таблицы.
struct MoveQuery {
    std::string table;
    std::string column;
    std::string field;
    // Записать и туда, где в поле другое значение.
    bool overwrite = false;
    // От SqlDialect::moveValue.
    Conversion value;
};

// Часть списка записей. Порядок - по колонке sort, затем по id, в обе стороны его даёт индекс
// ColumnDefinition::sorted.
struct ListSelect {
    struct Column {
        std::string name;
        // Представление: колонка presentation в строке таблицы target, на которую ведёт ссылка.
        // Пусто - не нужно.
        std::string target = {};
        std::string presentation = {};
        // Строка длиннее стольких символов обрезается, в конце - многоточие. 0 - не обрезать.
        std::size_t maxLength = 0;
    };
    struct Condition {
        std::string column;
        kernel::Comparison comparison = kernel::Comparison::Equal;
    };

    std::string table;
    std::vector<Column> columns;
    std::vector<Condition> conditions = {};
    std::string sort;
    bool descending = false;
    // Только строки, где sort пуст, иначе - только остальные. Пустые идут в конце списка, поэтому
    // их читает отдельный запрос: одним индексом такой порядок по убыванию не получить.
    bool emptySort = false;
    // Продолжить после строки, заданной параметрами.
    bool after = false;
    bool withDeleted = false;
    std::size_t limit = 0;
};

// Строит SQL для конкретной СУБД. Команды выполняются по порядку в одной транзакции.
class PLATFORM_STORAGE_EXPORT SqlDialect {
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
    // Индексы (indexed и sorted) и внешний ключ одной колонки. Снятие того, чего нет, ничего не
    // делает.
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
    // Значения columns для каждой из rowCount строк подряд.
    virtual std::string insertRows(const std::string& table,
                                   const std::vector<std::string>& columns,
                                   std::size_t rowCount) const = 0;
    // Больше параметров в одном запросе СУБД не принимает.
    virtual std::size_t maxParameters() const noexcept = 0;
    // Значения columns, затем id строки.
    virtual std::string updateRow(const std::string& table,
                                  const std::vector<std::string>& columns) const = 0;
    // id строки.
    virtual std::string deleteRow(const std::string& table) const = 0;
    // id записи.
    virtual std::string selectRecord(const std::string& table,
                                     const std::vector<std::string>& columns,
                                     RowLock lock) const = 0;
    // id записей, их число - count. Строки, которых нет, в результат не попадают.
    virtual std::string selectByIds(const std::string& table,
                                    const std::vector<std::string>& columns,
                                    std::size_t count) const = 0;
    // Записи, у которых в строковой колонке column этот текст без учёта регистра, по возрастанию
    // id. Параметр: текст. Колонка: id.
    virtual std::string selectByText(const std::string& table, const std::string& column) const = 0;
    // Строки табличной части по порядку. id записи-владельца.
    virtual std::string selectPartRows(const std::string& table,
                                       const std::vector<std::string>& columns) const = 0;

    // Параметры: значения conditions, кроме Empty и NotEmpty; с after - значение sort, если это не
    // id и не emptySort, и id. Колонки: columns по порядку, за каждой с представлением - оно.
    virtual std::string selectList(const ListSelect& list) const = 0;
    // Журнал изменений. Параметры обоих запросов: имя Record, id записи, наименьшая и
    // наибольшая версии.
    // Сохранения по возрастанию версии. Колонки: version, commit_id, changed_by, changed_at.
    virtual std::string selectChanges() const = 0;
    // Изменённые значения тех же сохранений по возрастанию версии.
    // Колонки: version, table_name, row_id, column_name, old_value, new_value.
    virtual std::string selectChangeValues() const = 0;
    // Сохранения одного пакета. Параметр: commit_id.
    // Колонки: record, record_id, version, changed_by, changed_at.
    virtual std::string selectCommit() const = 0;
    // Пользователи по логину без учёта регистра, по возрастанию id. Параметр: логин.
    // Колонки: id, name, deleted, хеш пароля или NULL.
    virtual std::string selectAccounts() const = 0;
    // Права пользователя по его ролям, не помеченным на удаление (D-066). Параметр: id
    // пользователя, не помеченного на удаление. Колонки: role, record, read, change, mark_deleted;
    // у роли без строк прав последние четыре пусты.
    virtual std::string selectUserRights() const = 0;

    // Имя таблицы или колонки в SQL. Имена приходят и из базы, поэтому подходит любое.
    virtual std::string quoteName(std::string_view name) const = 0;

    // Запросы к служебным таблицам. Значения передаются параметрами, в комментарии их порядок.
    // Без параметров. Все строки, колонки columns, порядок по orderBy.
    virtual std::string selectRows(const std::string& table,
                                   const std::vector<std::string>& columns,
                                   const std::vector<std::string>& orderBy) const = 0;
    // Значения keys. Колонки columns строк, где каждая из keys равна своему значению.
    virtual std::string selectByKeys(const std::string& table,
                                     const std::vector<std::string>& columns,
                                     const std::vector<std::string>& keys) const = 0;
    // Значения columns, затем keys. Меняет строки, где каждая из keys равна своему значению.
    virtual std::string updateByKeys(const std::string& table,
                                     const std::vector<std::string>& columns,
                                     const std::vector<std::string>& keys) const = 0;
    // Значения keys. Без keys удаляет все строки.
    virtual std::string deleteByKeys(const std::string& table,
                                     const std::vector<std::string>& keys) const = 0;

    // Условия на строки таблицы. Условие строит только диалект, его текст лишь передаётся
    // в запросы ниже.
    // Значение колонки не пусто.
    virtual std::string filled(const std::string& column) const = 0;
    // Непустое значение колонки, которое conversion изменит или сделает пустым.
    virtual std::string changedBy(const std::string& column,
                                  const Conversion& conversion) const = 0;
    // Непустая ссылка, для которой нет строки в table.
    virtual std::string dangling(const std::string& column, const std::string& table) const = 0;

    // Запросы к таблицам Record без параметров.
    // Число строк, с пустым condition - всех. Одна колонка.
    virtual std::string countRows(const std::string& table, const std::string& condition) const = 0;
    virtual std::string deleteRows(const std::string& table,
                                   const std::string& condition) const = 0;
    // Делает колонку пустой в строках condition.
    virtual std::string clearColumn(const std::string& table, const std::string& column,
                                    const std::string& condition) const = 0;
    // Значения колонки from - в колонку to во всех строках.
    virtual std::string copyColumn(const std::string& table, const std::string& from,
                                   const std::string& to) const = 0;

    // Перенос колонки в поле (D-057). Значение source в типе target, у ссылки - только на
    // существующие строки. Условие changed уже без NULL. nullopt - значения не переводятся.
    virtual std::optional<Conversion> moveValue(const ColumnDefinition& source,
                                                const ColumnDefinition& target) const = 0;
    // Колонки: без изменений, изменятся, затрут другое значение, не переводятся, поле уже
    // заполнено - всё о строках с непустой колонкой.
    virtual std::string countMove(const MoveQuery& move) const = 0;
    // Строки, в которые перенос запишет значение, по возрастанию id. Колонки: id, у табличной
    // части record_id, значение в типе поля.
    virtual std::string selectMove(const MoveQuery& move, bool tablePart) const = 0;

    // Значение параметра запроса. nullopt - NULL.
    virtual std::optional<std::string> toText(const kernel::Value& value) const = 0;
    // Значение колонки из результата запроса. StorageError, если текст не подходит к типу.
    virtual kernel::Value fromText(const std::optional<std::string>& text,
                                   ColumnKind kind) const = 0;
};

} // namespace platform::storage
