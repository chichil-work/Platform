#pragma once

#include <platform/kernel/Schema.hpp>
#include <platform/storage/ApplyMigrations.hpp>
#include <platform/storage/DatabaseServer.hpp>

#include <memory>
#include <string>
#include <vector>

namespace platform::server {

// Всё, что модули дают серверу.
struct Configuration {
    kernel::Schema schema;
    // Зависимости раньше зависящих от них.
    std::vector<storage::ModuleMigrations> migrations;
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
    // Реорганизация удалит данные и ждёт подтверждения. База не изменена.
    NeedsConfirmation,
    // После всех шагов таблицы не совпали с описанием Record: забыт шаг миграции.
    // База не изменена.
    TablesDiffer,
    // Реорганизация не удалась. База не изменена.
    Failed
};

struct InfobaseStatus {
    Infobase infobase;
    InfobaseState state = InfobaseState::Failed;
    // Выполненные шаги, а при NeedsConfirmation - те, что предстоит выполнить.
    storage::MigrationReport report = {};
    // Только при TablesDiffer: "нет колонки trade_product.weight".
    std::vector<std::string> differences = {};
    // Только при Failed.
    std::string error = {};
};

// Таблицы служебной базы со списком информационных баз. Выпущенные шаги не меняются, как и
// у модулей.
std::vector<storage::ModuleMigrations> catalogMigrations();

// Удалять ли данные, если этого требует реорганизация.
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

    // Заготовка шагов, которых не хватает, чтобы таблицы совпали с описанием Record.
    // Пустая строка, если хватает. Считается во временной базе, информационные базы не затрагивает.
    std::string draftMigrations();

private:
    std::unique_ptr<storage::Connection> openCatalog();
    InfobaseStatus updateTables(const Infobase& infobase, DataLossPolicy policy);

    std::unique_ptr<storage::DatabaseServer> server_;
    Configuration configuration_;
    std::string catalogDatabase_;
};

} // namespace platform::server
