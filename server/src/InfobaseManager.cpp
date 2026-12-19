#include "InfobaseManager.hpp"

#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/CompareTables.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <string>
#include <utility>

namespace platform::server {

namespace {

using storage::StorageError;

// Отделяет информационные базы от остальных баз в той же СУБД.
constexpr const char* kDatabasePrefix = "infobase_";
constexpr const char* kPostgreSqlName = "postgresql";
// Список информационных баз в служебной базе.
constexpr const char* kInfobaseTable = "catalog_infobase";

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

} // namespace

storage::Target catalogTarget() {
    constexpr std::size_t kEngineLength = 20;

    storage::ColumnDefinition name = requiredString("name", kernel::kMaxNameLength);
    name.primaryKey = true;
    storage::ColumnDefinition createdAt{"created_at", {storage::ColumnKind::DateTime}};
    createdAt.notNull = true;
    const storage::TableDefinition infobases{
        kInfobaseTable,
        {
            name,
            requiredString("engine", kEngineLength),
            requiredString("database_name", kernel::kMaxNameLength),
            createdAt,
        }};
    return {{infobases}, {}, std::vector<storage::ModuleUpdates>{{"catalog", 1, {}}}};
}

namespace {

std::vector<Infobase> readInfobases(storage::Transaction& transaction,
                                    const storage::SqlDialect& dialect) {
    std::vector<Infobase> infobases;
    for (const storage::Transaction::Row& row : transaction.query(
             dialect.selectRows(kInfobaseTable, {"name", "engine", "database_name"}, {"name"}))) {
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
    std::string text = "После реорганизации таблицы не совпали с описанием Record. Это ошибка "
                       "платформы, сообщите разработчику:";
    for (const std::string& difference : status.differences) {
        text += "\n    " + difference;
    }
    return text;
}

} // namespace

InfobaseManager::InfobaseManager(std::unique_ptr<storage::DatabaseServer> server,
                                 Configuration configuration, std::string catalogDatabase)
    : server_(std::move(server)), configuration_(std::move(configuration)),
      catalogDatabase_(std::move(catalogDatabase)) {}

std::vector<Infobase> InfobaseManager::list() {
    const auto catalog = openCatalog();
    return readInfobases(*catalog->begin(), catalog->dialect());
}

void InfobaseManager::create(const std::string& name) {
    const Infobase infobase = newInfobase(name);

    const auto catalog = openCatalog();
    const auto transaction = catalog->begin();
    // Чтобы два администратора не создали одну и ту же базу одновременно.
    transaction->lockDatabase();
    if (findInfobase(readInfobases(*transaction, catalog->dialect()), name) != nullptr) {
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
        const storage::SqlDialect& dialect = catalog->dialect();
        transaction->query(
            dialect.insertRow(kInfobaseTable, {"name", "engine", "database_name", "created_at"}),
            {infobase.name, engineName(infobase.engine), infobase.database,
             dialect.toText(kernel::DateTime::now())});
        transaction->commit();
    } catch (const std::exception&) {
        server_->dropDatabase(infobase.database);
        throw;
    }
}

InfobaseStatus InfobaseManager::update(const std::string& name, DataLossPolicy policy) {
    return updateTables(existing(name), policy);
}

std::vector<InfobaseStatus> InfobaseManager::updateAll() {
    std::vector<InfobaseStatus> statuses;
    for (const Infobase& infobase : list()) {
        statuses.push_back(updateTables(infobase, DataLossPolicy::Ask));
    }
    return statuses;
}

std::vector<storage::DeletedObject> InfobaseManager::deleted(const std::string& name) {
    const auto connection = server_->connect(existing(name).database);
    return storage::deletedObjects(*connection->begin(), connection->dialect());
}

std::vector<storage::DeletedObject> InfobaseManager::purgeDeleted(const std::string& name) {
    const auto connection = server_->connect(existing(name).database);
    const auto transaction = connection->begin();
    std::vector<storage::DeletedObject> purged =
        storage::purgeDeleted(*transaction, connection->dialect());
    transaction->commit();
    return purged;
}

std::vector<storage::DeletedColumn> InfobaseManager::deletedColumns(const std::string& name) {
    const auto connection = server_->connect(existing(name).database);
    return storage::deletedColumns(*connection->begin(), connection->dialect(),
                                   configuration_.schema);
}

storage::MoveCounts InfobaseManager::moveColumn(const std::string& name,
                                                const storage::ColumnMove& move,
                                                DataLossPolicy policy) {
    const auto connection = server_->connect(existing(name).database);
    const auto transaction = connection->begin();
    if (policy == DataLossPolicy::Ask) {
        return storage::planMove(*transaction, connection->dialect(), configuration_.schema, move);
    }
    // Чтобы два администратора не переносили одновременно.
    transaction->lockDatabase();
    const storage::MoveCounts counts = storage::moveColumn(
        *transaction, connection->dialect(), configuration_.schema, move, kernel::kSystemUserId);
    transaction->commit();
    return counts;
}

DemoDataReport InfobaseManager::addDemoData(const std::string& name) {
    const std::vector<storage::AuthoredCommit> steps =
        configuration_.demoData ? configuration_.demoData(configuration_.schema)
                                : std::vector<storage::AuthoredCommit>{};
    if (steps.empty() || steps.front().commit.changes.empty()) {
        throw StorageError("У установленных модулей нет демо-данных");
    }
    const auto connection = server_->connect(existing(name).database);
    const auto transaction = connection->begin();
    // Чтобы два администратора не добавили демо-данные одновременно.
    transaction->lockDatabase();
    storage::RecordStorage records(*transaction, connection->dialect(), configuration_.schema);

    DemoDataReport report;
    const kernel::ChangeSet& first = steps.front().commit.changes.front();
    if (records.load(first.record, first.id).has_value()) {
        report.alreadyAdded = true;
        return report;
    }
    std::vector<std::pair<std::string, std::size_t>> created;
    for (const storage::AuthoredCommit& step : steps) {
        records.save(step.commit, step.user);
        for (const kernel::ChangeSet& changes : step.commit.changes) {
            if (changes.baseVersion != 0) {
                continue;
            }
            const auto found =
                std::find_if(created.begin(), created.end(),
                             [&changes](const auto& item) { return item.first == changes.record; });
            if (found == created.end()) {
                created.emplace_back(changes.record, 1);
            } else {
                ++found->second;
            }
        }
    }
    transaction->commit();

    for (const auto& [record, count] : created) {
        report.created.push_back(record + ": " + std::to_string(count));
    }
    report.commits = steps.size();
    return report;
}

Infobase InfobaseManager::existing(const std::string& name) {
    const std::vector<Infobase> infobases = list();
    const Infobase* found = findInfobase(infobases, name);
    if (found == nullptr) {
        throw StorageError("Нет информационной базы \"" + name + "\"");
    }
    return *found;
}

std::unique_ptr<storage::Connection> InfobaseManager::openCatalog() {
    if (!server_->databaseExists(catalogDatabase_)) {
        server_->createDatabase(catalogDatabase_);
    }
    auto catalog = server_->connect(catalogDatabase_);
    const auto transaction = catalog->begin();
    const storage::ReorganizationReport report =
        storage::reorganize(*transaction, catalog->dialect(), catalogTarget());
    // Список баз не теряет данные молча: такая реорганизация - ошибка сборки.
    if (!report.losses.empty() || !report.differences.empty()) {
        throw StorageError("Служебная база " + catalogDatabase_ +
                           " не приводится к описанию списка информационных баз без потерь");
    }
    transaction->commit();
    return catalog;
}

InfobaseStatus InfobaseManager::updateTables(const Infobase& infobase, DataLossPolicy policy) {
    InfobaseStatus status{infobase};
    try {
        const auto connection = server_->connect(infobase.database);
        const auto transaction = connection->begin();
        status.report =
            storage::reorganize(*transaction, connection->dialect(),
                                storage::targetOf(configuration_.schema, configuration_.modules));
        for (const storage::TableDifference& difference : status.report.differences) {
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
