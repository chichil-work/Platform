#pragma once

#include <platform/kernel/Schema.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// Описание таблиц, не зависящее от СУБД.
namespace platform::storage {

enum class ColumnKind { Boolean, Integer, Decimal, String, Text, Date, DateTime, Uuid };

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

struct TableDefinition {
    std::string name;
    std::vector<ColumnDefinition> columns = {};

    friend bool operator==(const TableDefinition&, const TableDefinition&) = default;
};

// Таблицы для всех Record схемы: у каждого своя, у каждой табличной части тоже.
// StorageError, если в схеме нет модуля platform: на его пользователей ссылаются все записи.
std::vector<TableDefinition> describeTables(const kernel::Schema& schema);

} // namespace platform::storage
