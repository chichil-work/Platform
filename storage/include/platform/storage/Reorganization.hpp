#pragma once

#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/storage/CompareTables.hpp>
#include <platform/storage/DatabaseEngine.hpp>
#include <platform/storage/Export.hpp>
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
PLATFORM_STORAGE_EXPORT UpdateHandler sqlHandler(int version, std::string name,
                                                 std::vector<EngineSql> variants);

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
    // Модули, которые реорганизация убирает из базы (D-089): их таблицы становятся лишними.
    std::vector<std::string> removedModules = {};
};

// Подсказки из previousNames. Для табличной части - все сочетания прежних и текущих имён Record и
// части.
PLATFORM_STORAGE_EXPORT std::vector<RenameHint> renameHints(const kernel::Schema& schema);

// Таблицы и подсказки схемы. Модулю схемы без ModuleUpdates достаётся версия 1 без обработчиков.
// StorageError, если в updates есть модуль, которого нет в схеме.
PLATFORM_STORAGE_EXPORT Target targetOf(const kernel::Schema& schema,
                                        std::vector<ModuleUpdates> updates);

// Модули, которые записаны в базе, но которых нет ни в target.modules, ни в
// target.removedModules (D-089). По алфавиту. Базу не меняет.
PLATFORM_STORAGE_EXPORT std::vector<std::string>
missingModules(Transaction& transaction, const SqlDialect& dialect, const Target& target);

// Значения колонки, которые изменит смена типа или новая ссылка (D-052).
struct DataLoss {
    std::string table;
    std::string column;
    // Сколько значений изменится или станет пустыми, всегда больше нуля.
    std::int64_t count = 0;
    // Удалённая колонка с прежними значениями. Пусто - удалятся строки табличной части без
    // записи-владельца: так сделало бы каскадное удаление.
    std::string kept;

    friend bool operator==(const DataLoss&, const DataLoss&) = default;
};

struct ReorganizationReport {
    // Что сделано, по порядку: "добавлена колонка trade_product.weight".
    std::vector<std::string> actions;
    std::vector<DataLoss> losses;
    // Расхождения с описанием после реорганизации. Не пусто - ошибка платформы.
    std::vector<TableDifference> differences;
};

// Служебные таблицы реорганизации: версии модулей, прежние имена и удалённое (D-050), а также
// пароли (kPasswordTable, D-065), ключи черновиков (kDraftKeyTable, D-092), открытые формы
// (kOpenFormTable, D-095) и отложенные правки (kPostponedTable, D-091). Их устройство только
// растёт: база, которую открыла новая сборка, должна открываться и старой. Таблица или колонка,
// которой не хватает в уже реорганизованной базе, - действие реорганизации: run такую базу не
// откроет (D-072).
inline constexpr const char* kModuleTable = "platform__module";
inline constexpr const char* kRenameTable = "platform__rename";
inline constexpr const char* kDeletedTable = "platform__deleted";
PLATFORM_STORAGE_EXPORT std::vector<TableDefinition> reorganizationTables();

// Приводит базу к target. Лишнее с данными не удаляет, а переименовывает (D-050). Транзакцию
// фиксирует вызывающий: если losses не пуст, можно сначала спросить администратора (D-040).
// StorageError, если target составлен неверно или реорганизация невозможна.
PLATFORM_STORAGE_EXPORT ReorganizationReport reorganize(Transaction& transaction,
                                                        const SqlDialect& dialect,
                                                        const Target& target);

// Имя удалённой колонки или таблицы: "price__deleted", если занято - "price__deleted_2" и дальше.
// Длинное name укорачивается так, чтобы имя с суффиксом было не длиннее 63 символов.
PLATFORM_STORAGE_EXPORT std::string
deletedName(const std::string& name, const std::function<bool(const std::string&)>& isTaken);

enum class DeletionReason {
    // Нет в описании.
    Removed,
    // Копия прежних значений до смены типа (D-052).
    TypeChange
};

// Колонка или таблица, удалённая реорганизацией (D-050).
struct DeletedObject {
    // Таблица, где лежит колонка, или сама удалённая таблица.
    std::string table;
    // Пусто - удалена таблица.
    std::string column;
    std::string originalName;
    DeletionReason reason = DeletionReason::Removed;
    kernel::DateTime deletedAt;
    // Заполненных значений в колонке или строк в таблице.
    std::int64_t count = 0;
};

// Удалённое, по возрастанию времени.
PLATFORM_STORAGE_EXPORT std::vector<DeletedObject> deletedObjects(Transaction& transaction,
                                                                  const SqlDialect& dialect);
// Удаляет удалённое окончательно, в журнале изменений имя получает пометку времени.
// Возвращает, что удалено. Транзакцию фиксирует вызывающий.
PLATFORM_STORAGE_EXPORT std::vector<DeletedObject> purgeDeleted(Transaction& transaction,
                                                                const SqlDialect& dialect);

} // namespace platform::storage
