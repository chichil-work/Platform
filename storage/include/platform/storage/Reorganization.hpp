#pragma once

#include <platform/kernel/Schema.hpp>
#include <platform/storage/CompareTables.hpp>
#include <platform/storage/DatabaseEngine.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/TableDefinition.hpp>
#include <platform/storage/Transaction.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Реорганизация (D-049): сервер приводит таблицы базы к описанию своих модулей, сравнивая одно
// с другим. Повысили версию сервера или понизили - разницы нет.
namespace platform::storage {

// Готовый SQL для одной СУБД.
struct EngineSql {
    DatabaseEngine engine = DatabaseEngine::PostgreSql;
    std::string sql;
};

// Код модуля для того, что не сводится к одному полю, и для начальных данных.
// Работает с таблицами в том виде, к которому их уже привела реорганизация. Выполняется снова
// после понижения и повторного повышения версии, поэтому повторный запуск не должен ничего ломать.
struct UpdateHandler {
    // Версия модуля, с которой обработчик нужен.
    int version = 0;
    // По правилам kernel::isValidName: "split_name".
    std::string name;
    std::function<void(Transaction&, const SqlDialect&)> run;
};

// Обработчик из готового SQL. Если варианта для СУБД нет, при запуске - StorageError.
UpdateHandler sqlHandler(int version, std::string name, std::vector<EngineSql> variants);

struct ModuleUpdates {
    std::string module;
    // Растёт, когда появляется обработчик. Поля меняются и без новой версии.
    int version = 1;
    std::vector<UpdateHandler> handlers = {};
};

// Прежнее имя таблицы (scope пустой) или колонки таблицы scope (D-051).
struct RenameHint {
    std::string scope;
    std::string oldName;
    std::string newName;

    friend bool operator==(const RenameHint&, const RenameHint&) = default;
};

// Всё, к чему реорганизация приводит базу.
struct Target {
    // Полные таблицы вида Plain.
    std::vector<TableDefinition> tables;
    std::vector<RenameHint> renames = {};
    // Зависимости раньше зависящих. Таблица принадлежит модулю по префиксу имени: таблицы модулей,
    // которых нет в tables, лишние.
    std::vector<ModuleUpdates> modules = {};
};

// Подсказки из previousNames. Для табличной части - все сочетания прежних и текущих имён Record и
// части.
std::vector<RenameHint> renameHints(const kernel::Schema& schema);

// Таблицы и подсказки схемы. Модулю схемы без ModuleUpdates достаётся версия 1 без обработчиков.
// StorageError, если в updates есть модуль, которого нет в схеме.
Target targetOf(const kernel::Schema& schema, std::vector<ModuleUpdates> updates);

struct DataLoss {
    std::string table;
    // Пусто - удаляется вся таблица.
    std::string column;
    // Заполненных значений в колонке или строк в таблице, всегда больше нуля.
    std::int64_t count = 0;

    friend bool operator==(const DataLoss&, const DataLoss&) = default;
};

struct ReorganizationReport {
    // Что сделано, по порядку: "добавлена колонка trade_product.weight".
    std::vector<std::string> actions;
    std::vector<DataLoss> losses;
    // Расхождения с описанием после реорганизации. Не пусто - ошибка платформы.
    std::vector<TableDifference> differences;
};

// Служебные таблицы реорганизации: версии модулей и прежние имена. Их устройство только растёт:
// база, которую открыла новая сборка, должна открываться и старой.
inline constexpr const char* kModuleTable = "platform__module";
inline constexpr const char* kRenameTable = "platform__rename";
std::vector<TableDefinition> reorganizationTables();

// Приводит базу к target. Транзакцию фиксирует вызывающий: если losses не пуст, можно сначала
// спросить администратора (D-040).
// StorageError, если target составлен неверно или реорганизация невозможна.
ReorganizationReport reorganize(Transaction& transaction, const SqlDialect& dialect,
                                const Target& target);

} // namespace platform::storage
