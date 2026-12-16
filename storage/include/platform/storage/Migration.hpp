#pragma once

#include <platform/storage/DatabaseEngine.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <string>
#include <variant>
#include <vector>

// Шаги миграций. Описывают изменения таблиц без привязки к СУБД.
//
// Модуль меняет только своё: таблицы с его префиксом, а в чужих таблицах - колонки с его префиксом.
// Исключение - ExecuteSql, за ним следит автор шага.
namespace platform::storage {

// Таблицы одной операции могут ссылаться друг на друга в любом порядке.
struct CreateTables {
    std::vector<TableDefinition> tables;
};

struct DropTable {
    std::string table;
};

struct AddColumn {
    std::string table;
    ColumnDefinition column;
};

struct RenameColumn {
    std::string table;
    std::string column;
    std::string newName;
};

// Только без потери данных: длиннее строка, строка в текст, шире число, целое в дробное.
// Остальные преобразования - через новую колонку и ExecuteSql.
struct ChangeColumnType {
    std::string table;
    std::string column;
    ColumnType from;
    ColumnType to;
};

// Безвозвратно удаляет данные колонки.
struct DropColumn {
    std::string table;
    std::string column;
};

struct EngineSql {
    DatabaseEngine engine;
    std::string sql;
};

// Готовый SQL, когда остальных операций мало. Нужен вариант для каждой СУБД, где работает модуль.
struct ExecuteSql {
    std::vector<EngineSql> variants;
};

using MigrationOperation = std::variant<CreateTables, DropTable, AddColumn, RenameColumn,
                                        ChangeColumnType, DropColumn, ExecuteSql>;

struct StepReference {
    std::string module;
    int number = 0;
};

// Выпущенный шаг менять нельзя, ошибка исправляется новым шагом.
struct MigrationStep {
    // По порядку от 1, без пропусков.
    int number = 0;
    // По правилам kernel::isValidName: "rename_price".
    std::string name;
    std::vector<MigrationOperation> operations;
    // Шаги модулей-зависимостей, без которых этот не сработает.
    std::vector<StepReference> after = {};
};

struct ModuleMigrations {
    std::string module;
    std::vector<MigrationStep> steps;
};

} // namespace platform::storage
