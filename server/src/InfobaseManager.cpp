#include "InfobaseManager.hpp"

#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/storage/CompareTables.hpp>
#include <platform/storage/DraftMigrations.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <utility>

namespace platform::server {

namespace {

using storage::StorageError;

// Отделяет информационные базы от остальных баз в той же СУБД.
constexpr const char* kDatabasePrefix = "infobase_";
constexpr const char* kPostgreSqlName = "postgresql";

std::string engineName(storage::DatabaseEngine engine) {
    switch (engine) {
    case storage::DatabaseEngine::PostgreSql:
        return kPostgreSqlName;
    }
    throw StorageError("Неизвестная СУБД");
}

storage::DatabaseEngine parseEngine(const std::string& name) {
    if (name == kPostgreSqlName) {
        return storage::DatabaseEngine::PostgreSql;
    }
    throw StorageError("Неизвестная СУБД: " + name);
}

storage::ColumnDefinition requiredString(std::string name, std::size_t maxLength) {
    storage::ColumnDefinition column{std::move(name),
                                     {storage::ColumnKind::String, 0, 0, maxLength}};
    column.notNull = true;
    return column;
}

// Таблицы служебной базы. Выпущенные шаги не меняются, как и у модулей.
std::vector<storage::ModuleMigrations> catalogMigrations() {
    constexpr std::size_t kEngineLength = 20;

    storage::ColumnDefinition name = requiredString("name", kernel::kMaxNameLength);
    name.primaryKey = true;
    storage::ColumnDefinition createdAt{"created_at", {storage::ColumnKind::DateTime}};
    createdAt.notNull = true;
    const storage::TableDefinition infobases{
        "catalog_infobase",
        {
            name,
            requiredString("engine", kEngineLength),
            requiredString("database_name", kernel::kMaxNameLength),
            createdAt,
        }};
    return {{"catalog", {{1, "create_tables", {storage::CreateTables{{infobases}}}}}}};
}

std::vector<Infobase> readInfobases(storage::Transaction& transaction) {
    std::vector<Infobase> infobases;
    for (const storage::Transaction::Row& row : transaction.query(
             "SELECT name, engine, database_name FROM catalog_infobase ORDER BY name")) {
        infobases.push_back({row.at(0).value(), parseEngine(row.at(1).value()), row.at(2).value()});
    }
    return infobases;
}

// nullptr, если такой базы нет.
const Infobase* findInfobase(const std::vector<Infobase>& infobases, const std::string& name) {
    for (const Infobase& infobase : infobases) {
        if (infobase.name == name) {
            return &infobase;
        }
    }
    return nullptr;
}

Infobase newInfobase(const std::string& name) {
    Infobase infobase{name, storage::DatabaseEngine::PostgreSql, kDatabasePrefix + name};
    if (!kernel::isValidName(name) || !kernel::isValidName(infobase.database)) {
        throw StorageError("Неверное имя информационной базы \"" + name +
                           "\": нужны строчные латинские буквы, цифры и одиночные "
                           "подчёркивания, первой - буква, всего не больше 54 символов");
    }
    return infobase;
}

std::string describeFailure(const InfobaseStatus& status) {
    if (status.state != InfobaseState::TablesDiffer) {
        return status.error;
    }
    std::string text = "Таблицы не совпадают с описанием Record, нужен новый шаг миграции:";
    for (const std::string& difference : status.differences) {
        text += "\n    " + difference;
    }
    return text;
}

std::string temporaryDatabaseName() {
    std::string id = kernel::Uuid::generateV7().toString();
    id.erase(std::remove(id.begin(), id.end(), '-'), id.end());
    return "platform_draft_" + id;
}

} // namespace

InfobaseManager::InfobaseManager(std::unique_ptr<storage::DatabaseServer> server,
                                 Configuration configuration, std::string catalogDatabase)
    : server_(std::move(server)), configuration_(std::move(configuration)),
      catalogDatabase_(std::move(catalogDatabase)) {}

std::vector<Infobase> InfobaseManager::list() {
    const auto catalog = openCatalog();
    return readInfobases(*catalog->begin());
}

void InfobaseManager::create(const std::string& name) {
    const Infobase infobase = newInfobase(name);

    const auto catalog = openCatalog();
    const auto transaction = catalog->begin();
    // Чтобы два администратора не создали одну и ту же базу одновременно.
    transaction->lockDatabase();
    if (findInfobase(readInfobases(*transaction), name) != nullptr) {
        throw StorageError("Информационная база \"" + name + "\" уже есть");
    }
    if (server_->databaseExists(infobase.database)) {
        throw StorageError("В СУБД уже есть база \"" + infobase.database +
                           "\", которой нет в списке информационных баз. Удалите её или "
                           "выберите другое имя");
    }

    server_->createDatabase(infobase.database);
    try {
        // В новой базе данных администратора ещё нет, терять нечего.
        const InfobaseStatus status = updateTables(infobase, DataLossPolicy::Allow);
        if (status.state != InfobaseState::Ready) {
            throw StorageError(describeFailure(status));
        }
        // Имена проверены, кавычек в них нет.
        transaction->execute(
            "INSERT INTO catalog_infobase (name, engine, database_name, created_at) VALUES ('" +
            infobase.name + "', '" + engineName(infobase.engine) + "', '" + infobase.database +
            "', CURRENT_TIMESTAMP)");
        transaction->commit();
    } catch (const std::exception&) {
        server_->dropDatabase(infobase.database);
        throw;
    }
}

InfobaseStatus InfobaseManager::update(const std::string& name, DataLossPolicy policy) {
    const std::vector<Infobase> infobases = list();
    const Infobase* infobase = findInfobase(infobases, name);
    if (infobase == nullptr) {
        throw StorageError("Нет информационной базы \"" + name + "\"");
    }
    return updateTables(*infobase, policy);
}

std::vector<InfobaseStatus> InfobaseManager::updateAll() {
    std::vector<InfobaseStatus> statuses;
    for (const Infobase& infobase : list()) {
        statuses.push_back(updateTables(infobase, DataLossPolicy::Ask));
    }
    return statuses;
}

std::string InfobaseManager::draftMigrations() {
    const std::string database = temporaryDatabaseName();
    server_->createDatabase(database);
    std::string draft;
    try {
        const auto connection = server_->connect(database);
        const auto transaction = connection->begin();
        storage::applyMigrations(*transaction, connection->dialect(), configuration_.migrations);
        draft = storage::draftMigrations(
            storage::compareTables(configuration_.schema, transaction->readTables()),
            configuration_.schema, configuration_.migrations);
    } catch (const std::exception&) {
        server_->dropDatabase(database);
        throw;
    }
    server_->dropDatabase(database);
    return draft;
}

std::unique_ptr<storage::Connection> InfobaseManager::openCatalog() {
    if (!server_->databaseExists(catalogDatabase_)) {
        server_->createDatabase(catalogDatabase_);
    }
    auto catalog = server_->connect(catalogDatabase_);
    const auto transaction = catalog->begin();
    storage::applyMigrations(*transaction, catalog->dialect(), catalogMigrations());
    transaction->commit();
    return catalog;
}

InfobaseStatus InfobaseManager::updateTables(const Infobase& infobase, DataLossPolicy policy) {
    InfobaseStatus status{infobase};
    try {
        const auto connection = server_->connect(infobase.database);
        const auto transaction = connection->begin();
        status.report = storage::applyMigrations(*transaction, connection->dialect(),
                                                 configuration_.migrations);
        for (const storage::TableDifference& difference :
             storage::compareTables(configuration_.schema, transaction->readTables())) {
            status.differences.push_back(storage::describeDifference(difference));
        }
        if (!status.differences.empty()) {
            status.state = InfobaseState::TablesDiffer;
            return status;
        }
        if (!status.report.losses.empty() && policy == DataLossPolicy::Ask) {
            // Транзакция не зафиксирована: все изменения откатятся.
            status.state = InfobaseState::NeedsConfirmation;
            return status;
        }
        transaction->commit();
        status.state = InfobaseState::Ready;
    } catch (const std::exception& error) {
        status.state = InfobaseState::Failed;
        status.report = {};
        status.error = error.what();
    }
    return status;
}

} // namespace platform::server
