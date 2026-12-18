#pragma once

#include <platform/kernel/Schema.hpp>
#include <platform/storage/ColumnMove.hpp>
#include <platform/storage/DatabaseServer.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/Reorganization.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace platform::server {

// Всё, что модули дают серверу.
struct Configuration {
    kernel::Schema schema;
    // Версии и обработчики обновления. Модулю без них достаётся версия 1.
    std::vector<storage::ModuleUpdates> modules;
    // Демо-данные модулей для команды add-demo-data: пакеты в порядке сохранения. Строятся
    // только этой командой, чтобы ошибка в них не мешала запуску сервера. Пусто - их нет.
    std::function<std::vector<storage::AuthoredCommit>(const kernel::Schema&)> demoData = {};
};

// Информационная база: отдельная база данных со своими пользователями и данными.
struct Infobase {
    std::string name;
    storage::DatabaseEngine engine = storage::DatabaseEngine::PostgreSql;
    // Имя базы в СУБД.
    std::string database;
};

enum class InfobaseState {
    // Таблицы в порядке, с базой можно работать.
    Ready,
    // Смена типа изменит значения и ждёт подтверждения (D-052). База не изменена.
    NeedsConfirmation,
    // После реорганизации таблицы не совпали с описанием Record: ошибка платформы.
    // База не изменена.
    TablesDiffer,
    // Реорганизация не удалась. База не изменена.
    Failed
};

struct InfobaseStatus {
    Infobase infobase;
    InfobaseState state = InfobaseState::Failed;
    // Что сделала реорганизация, а при NeedsConfirmation - что сделает после подтверждения.
    storage::ReorganizationReport report = {};
    // Только при TablesDiffer: "нет колонки trade_product.weight".
    std::vector<std::string> differences = {};
    // Только при Failed.
    std::string error = {};
};

// Что сделала команда add-demo-data.
struct DemoDataReport {
    // Демо-данные уже были, база не изменена.
    bool alreadyAdded = false;
    // Сколько записей создано, по Record в порядке первого сохранения: "trade_unit: 3".
    std::vector<std::string> created = {};
    std::size_t commits = 0;
};

// Таблицы служебной базы со списком информационных баз.
storage::Target catalogTarget();

// Менять ли значения, если этого требует смена типа или новая ссылка (D-052).
enum class DataLossPolicy { Ask, Allow };

// Создаёт информационные базы, ведёт их список и реорганизует таблицы.
// Список хранится в служебной базе, она создаётся при первом обращении.
// Любая неудача - storage::StorageError.
class InfobaseManager {
public:
    InfobaseManager(std::unique_ptr<storage::DatabaseServer> server, Configuration configuration,
                    std::string catalogDatabase = "platform_catalog");

    // По алфавиту.
    std::vector<Infobase> list();

    // Новая база с готовыми таблицами. Если что-то не удалось, от неё ничего не остаётся.
    void create(const std::string& name);

    // Реорганизует таблицы. Ошибка самой реорганизации - это состояние Failed, а не исключение.
    InfobaseStatus update(const std::string& name, DataLossPolicy policy);
    // Все базы. Неудача одной не мешает остальным.
    std::vector<InfobaseStatus> updateAll();

    // Удалённые колонки и таблицы базы (D-050). База не меняется.
    std::vector<storage::DeletedObject> deleted(const std::string& name);
    // Удаляет их окончательно. Возвращает, что удалено.
    std::vector<storage::DeletedObject> purgeDeleted(const std::string& name);

    // Удалённые колонки базы с полями для переноса (D-052). База не меняется.
    std::vector<storage::DeletedColumn> deletedColumns(const std::string& name);
    // Перенос значений удалённой колонки в поле (D-052, D-057): Ask - только посчитать, Allow -
    // перенести от имени Системы. Таблицы должны быть приведены к описанию, см. update.
    storage::MoveCounts moveColumn(const std::string& name, const storage::ColumnMove& move,
                                   DataLossPolicy policy);

    // Сохраняет демо-данные модулей обычным сохранением, все вместе или ничего. Уже есть ли они,
    // узнаёт по первой записи. Таблицы должны быть приведены к описанию, см. update.
    // StorageError, если у модулей нет демо-данных или сохранить не удалось.
    DemoDataReport addDemoData(const std::string& name);

private:
    // StorageError, если такой базы нет.
    Infobase existing(const std::string& name);
    std::unique_ptr<storage::Connection> openCatalog();
    InfobaseStatus updateTables(const Infobase& infobase, DataLossPolicy policy);

    std::unique_ptr<storage::DatabaseServer> server_;
    Configuration configuration_;
    std::string catalogDatabase_;
};

} // namespace platform::server
