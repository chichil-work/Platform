#pragma once

#include <platform/kernel/Schema.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Описание таблиц, не зависящее от СУБД.
namespace platform::storage {

enum class ColumnKind {
    Boolean,
    Integer,
    Decimal,
    String,
    Text,
    Date,
    DateTime,
    Uuid,
    // Тип, которого нет в платформе. Встречается только при чтении таблиц из СУБД.
    Other
};

struct ColumnType {
    ColumnKind kind = ColumnKind::Text;
    // Только для Decimal.
    int precision = 0;
    int scale = 0;
    // Только для String, в символах.
    std::size_t maxLength = 0;

    friend bool operator==(const ColumnType&, const ColumnType&) = default;
};

// Ссылка на колонку id другой таблицы.
struct ColumnReference {
    std::string table;
    // Удалять строку вместе с той, на которую она ссылается.
    bool cascade = false;

    friend bool operator==(const ColumnReference&, const ColumnReference&) = default;
};

struct ColumnDefinition {
    std::string name;
    ColumnType type = {};
    // Только у служебных колонок. Обязательность полей Record проверяет Record::validate():
    // иначе нельзя было бы добавить обязательное поле в таблицу, где уже есть записи.
    bool notNull = false;
    bool primaryKey = false;
    bool indexed = false;
    std::optional<ColumnReference> reference = {};

    friend bool operator==(const ColumnDefinition&, const ColumnDefinition&) = default;
};

enum class TableKind {
    // В columns перечислены все колонки.
    Plain,
    // Таблица Record или табличной части: в columns только поля модуля.
    Record,
    TablePart
};

struct TableDefinition {
    std::string name;
    std::vector<ColumnDefinition> columns = {};
    TableKind kind = TableKind::Plain;

    friend bool operator==(const TableDefinition&, const TableDefinition&) = default;
};

// Таблица Record: только поля модуля. Служебные колонки добавляет withServiceColumns.
TableDefinition recordTable(const std::string& record, const kernel::FieldSet& fields);
// Таблица строк табличной части, тоже только поля.
TableDefinition tablePartTable(const std::string& record, const std::string& part,
                               const kernel::FieldSet& fields);
ColumnDefinition fieldColumn(const kernel::FieldDescriptor& field);

// Та же таблица вида Plain: сначала служебные колонки, затем поля модуля.
// Владельца табличной части берёт из имени: trade_receipt__lines принадлежит trade_receipt.
TableDefinition withServiceColumns(const TableDefinition& table);

// Журнал изменений (D-045): строка на каждое сохранение записи и строки изменённых значений.
inline constexpr const char* kChangeTable = "platform_change";
inline constexpr const char* kChangeValueTable = "platform_change_value";
// Таблицы журнала изменений. Входят в describeTables, если в схеме есть модуль platform.
std::vector<TableDefinition> changeJournalTables();

// Полные таблицы вида Plain для всех Record схемы: у каждого своя, у каждой табличной части тоже.
// Если в схеме есть модуль platform, в конце идут таблицы журнала изменений.
// StorageError, если Record есть, а модуля platform нет: на его пользователей ссылаются все записи.
std::vector<TableDefinition> describeTables(const kernel::Schema& schema);

// Служебная таблица реорганизации: platform__module, platform__rename. Такие таблицы не сверяются
// с описанием Record, не переименовываются и не удаляются. Двойное подчёркивание после имени
// модуля не даёт им совпасть с таблицей Record.
bool isServiceTable(std::string_view table) noexcept;

} // namespace platform::storage
