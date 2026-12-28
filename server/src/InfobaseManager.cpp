#include "InfobaseManager.hpp"

#include "Password.hpp"
#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/storage/Accounts.hpp>
#include <platform/storage/CompareTables.hpp>
#include <platform/storage/DatabaseServer.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/storage/TableRows.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace platform::server {

namespace {

using storage::StorageError;

// Строк в одной части при чтении базы для копии.
constexpr std::size_t kBackupBatch = 1000;

std::size_t columnIndex(const storage::TableDefinition& table, const std::string& name) {
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        if (table.columns[i].name == name) {
            return i;
        }
    }
    throw StorageError("В таблице " + table.name + " нет колонки " + name);
}

// Версии модулей из служебной таблицы реорганизации. Нет таблицы - нет и версий.
std::vector<BackupModule> moduleVersions(storage::Transaction& snapshot,
                                         const storage::SqlDialect& dialect,
                                         const std::vector<storage::TableDefinition>& tables) {
    std::vector<BackupModule> modules;
    for (const storage::TableDefinition& table : tables) {
        if (table.name != storage::kModuleTable) {
            continue;
        }
        const std::size_t moduleColumn = columnIndex(table, "module");
        const std::size_t versionColumn = columnIndex(table, "version");
        storage::readTableRows(snapshot, dialect, table, kBackupBatch,
                               [&](const std::vector<storage::ValueRow>& rows) {
                                   for (const storage::ValueRow& row : rows) {
                                       modules.push_back(
                                           {std::get<std::string>(row.at(moduleColumn)),
                                            std::get<std::int64_t>(row.at(versionColumn))});
                                   }
                               });
    }
    return modules;
}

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

StorageError busyError(const std::string& name) {
    return StorageError("Информационная база \"" + name +
                        "\" занята работающим сервером (platform_server run). Остановите его и "
                        "повторите команду");
}

// Кто держит базу, которую СУБД отказалась удалить.
StorageError inUseError(const std::string& name,
                        const std::vector<storage::DatabaseSession>& sessions) {
    if (sessions.empty()) {
        return StorageError("Информационную базу \"" + name +
                            "\" не удалось удалить: к ней были подключены. Повторите команду");
    }
    std::string message =
        "Информационная база \"" + name + "\" открыта другими программами, удалить её нельзя:\n";
    for (const storage::DatabaseSession& session : sessions) {
        message += "  ";
        message += session.application.empty() ? "программа без имени" : session.application;
        message += ", процесс " + std::to_string(session.process);
        if (!session.user.empty()) {
            message += ", пользователь " + session.user;
        }
        if (!session.address.empty()) {
            message += ", адрес " + session.address;
        }
        if (!session.since.empty()) {
            message += ", с " + session.since;
        }
        message += '\n';
    }
    return StorageError(message + "Закройте их и повторите команду");
}

// Транзакция, которая меняет базу, сначала берёт блокировку таблиц (D-062).
void requireTablesLock(storage::Transaction& transaction, const std::string& name) {
    if (!transaction.tryLockTables()) {
        throw busyError(name);
    }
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
    constexpr std::size_t kLocaleLength = 35;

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
            // Пусто у баз старше этой настройки.
            {"locale", {storage::ColumnKind::String, 0, 0, kLocaleLength}},
        }};
    return {{infobases}, {}, std::vector<storage::ModuleUpdates>{{"catalog", 1, {}}}};
}

namespace {

std::vector<Infobase> readInfobases(storage::Transaction& transaction,
                                    const storage::SqlDialect& dialect) {
    std::vector<Infobase> infobases;
    for (const storage::Transaction::Row& row : transaction.query(dialect.selectRows(
             kInfobaseTable, {"name", "engine", "database_name", "locale"}, {"name"}))) {
        infobases.push_back({row.at(0).value(), parseEngine(row.at(1).value()), row.at(2).value(),
                             row.at(3).value_or("")});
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

void insertInfobase(storage::Transaction& transaction, const storage::SqlDialect& dialect,
                    const Infobase& infobase) {
    transaction.query(dialect.insertRow(kInfobaseTable, {"name", "engine", "database_name",
                                                         "created_at", "locale"}),
                      {infobase.name, engineName(infobase.engine), infobase.database,
                       dialect.toText(kernel::DateTime::now()), infobase.locale});
}

// Копию, сделанную более новой версией модуля, эта сборка не поймёт (D-075). Копию с модулем,
// которого у сборки нет, восстановить можно, но база будет закрыта, пока его нет на сервере
// (D-089).
void requireKnownModuleVersions(const BackupHeader& header, const InfobaseModules& modules) {
    for (const BackupModule& saved : header.modules) {
        const std::optional<int> version = modules.version(saved.name);
        if (version && saved.version > *version) {
            throw StorageError("Копия сделана более новой версией модуля " + saved.name +
                               " (версия " + std::to_string(saved.version) + ", у сервера " +
                               std::to_string(*version) + "). Восстановите её сервером новее");
        }
    }
}

// Временная база для развёртывания копии: её имя не совпадёт ни с одной информационной базой.
std::string restoreDatabaseName() {
    std::string id = kernel::Uuid::generateV7().toString();
    id.erase(std::remove(id.begin(), id.end(), '-'), id.end());
    return std::string(kDatabasePrefix) + "restore_" + id;
}

// Таблицы из копии и все её строки в одной транзакции: либо база развёрнута целиком, либо пуста.
void loadBackup(storage::Connection& connection, const std::filesystem::path& file,
                const BackupContents& contents) {
    std::vector<storage::TableDefinition> tables;
    for (const BackupTable& table : contents.tables) {
        tables.push_back(table.definition);
    }
    const storage::SqlDialect& dialect = connection.dialect();
    const auto transaction = connection.begin();
    for (const std::string& statement : dialect.createTables(tables)) {
        transaction->execute(statement);
    }
    // Ссылки отложенные: таблицы заполняются в порядке файла, проверка - в конце.
    readBackup(file, [&](const storage::TableDefinition& table,
                         const std::vector<storage::ValueRow>& rows) {
        storage::insertTableRows(*transaction, dialect, table, rows);
    });
    transaction->checkReferences();
    transaction->commit();
}

Infobase newInfobase(const std::string& name, const std::string& locale) {
    Infobase infobase{name, storage::DatabaseEngine::PostgreSql, kDatabasePrefix + name, locale};
    if (!kernel::isValidName(name) || !kernel::isValidName(infobase.database)) {
        throw StorageError("Неверное имя информационной базы \"" + name +
                           "\": нужны строчные латинские буквы, цифры и одиночные "
                           "подчёркивания, первой - буква, всего не больше 54 символов");
    }
    return infobase;
}

std::string describeProblems(const ModuleSet& modules) {
    std::string text;
    for (const std::string& problem : modules.problems) {
        text += (text.empty() ? "" : "\n") + problem;
    }
    return text;
}

std::string describeFailure(const InfobaseStatus& status) {
    if (status.state == InfobaseState::WrongModules) {
        return describeProblems(status.modules);
    }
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
                                 std::unique_ptr<const InfobaseModules> modules,
                                 std::string catalogDatabase, std::string delivery)
    : server_(std::move(server)), modules_(std::move(modules)),
      catalogDatabase_(std::move(catalogDatabase)), delivery_(std::move(delivery)) {}

std::vector<Infobase> InfobaseManager::list() {
    const auto catalog = openCatalog();
    return readInfobases(*catalog->begin(), catalog->dialect());
}

void InfobaseManager::create(const std::string& name, const std::string& locale) {
    const Infobase infobase = newInfobase(name, locale);
    const auto catalog = openCatalog();
    const auto transaction = catalog->begin();
    // Чтобы два администратора не создали одну и ту же базу одновременно.
    transaction->lockDatabase();
    if (findInfobase(readInfobases(*transaction, catalog->dialect()), name) != nullptr) {
        throw StorageError("Информационная база \"" + name + "\" уже есть");
    }
    // У новой базы файла настроек может ещё не быть: об этом - до её создания в СУБД.
    if (const ModuleSet modules = modules_->select(name, {}); !modules.configuration) {
        throw StorageError(describeProblems(modules));
    }
    if (server_->databaseExists(infobase.database)) {
        throw StorageError("В СУБД уже есть база \"" + infobase.database +
                           "\", которой нет в списке информационных баз. Удалите её или "
                           "выберите другое имя");
    }

    server_->createDatabase(infobase.database, {}, infobase.locale);
    try {
        // В новой базе данных администратора ещё нет, терять нечего.
        const InfobaseStatus status =
            updateTables(infobase, DataLossPolicy::Allow, Mode::Update).status;
        if (status.state != InfobaseState::Ready) {
            throw StorageError(describeFailure(status));
        }
        insertInfobase(*transaction, catalog->dialect(), infobase);
        transaction->commit();
    } catch (const std::exception&) {
        try {
            server_->dropDatabase(infobase.database);
        } catch (const std::exception&) {
            // Сообщить важнее о первой ошибке.
        }
        throw;
    }
}

std::optional<std::uint64_t> InfobaseManager::size(const std::string& name) {
    const Infobase infobase = existing(name);
    if (!server_->databaseExists(infobase.database)) {
        return std::nullopt;
    }
    return server_->databaseSize(infobase.database);
}

void InfobaseManager::drop(const std::string& name) {
    const auto catalog = openCatalog();
    const auto transaction = catalog->begin();
    // Чтобы базу не удалили одновременно с созданием или другим удалением.
    transaction->lockDatabase();
    const std::vector<Infobase> infobases = readInfobases(*transaction, catalog->dialect());
    const Infobase* infobase = findInfobase(infobases, name);
    if (infobase == nullptr) {
        throw StorageError("Нет информационной базы \"" + name + "\"");
    }
    const bool exists = server_->databaseExists(infobase->database);
    requireUnlocked(*infobase);
    transaction->query(catalog->dialect().deleteByKeys(kInfobaseTable, {"name"}), {name});
    if (exists) {
        try {
            server_->dropDatabase(infobase->database);
        } catch (const storage::DatabaseInUse& error) {
            // Транзакция не зафиксирована: имя остаётся в списке.
            throw inUseError(name, error.sessions());
        }
    }
    // Если фиксация не удастся уже после удаления базы, имя останется в списке, а повторная
    // команда его уберёт.
    transaction->commit();
}

BackupContents InfobaseManager::backup(const std::string& name, const std::filesystem::path& file) {
    const Infobase infobase = existing(name);
    const auto connection = server_->connect(infobase.database);
    std::vector<std::string> names;
    for (const storage::TableDefinition& table : connection->begin()->readTables()) {
        names.push_back(table.name);
    }
    const auto snapshot = connection->beginSnapshot();
    snapshot->lockForReading(names);
    const std::vector<storage::TableDefinition> tables = snapshot->readTables();
    if (tables.size() != names.size() ||
        !std::equal(tables.begin(), tables.end(), names.begin(),
                    [](const storage::TableDefinition& table, const std::string& tableName) {
                        return table.name == tableName;
                    })) {
        throw StorageError("Таблицы базы " + name +
                           " изменились во время копии. Повторите команду");
    }
    // До создания файла: копия либо полная, либо её нет.
    for (const storage::TableDefinition& table : tables) {
        storage::requireKnownColumns(table);
    }
    BackupHeader header;
    header.platformVersion = std::string(kernel::version());
    header.delivery = delivery_;
    header.sourceEngine = engineName(infobase.engine);
    header.infobase = infobase.name;
    header.locale = infobase.locale;
    header.createdAt = kernel::DateTime::now().toString();
    header.modules = moduleVersions(*snapshot, connection->dialect(), tables);
    BackupWriter writer(file, header);
    for (const storage::TableDefinition& table : tables) {
        writer.beginTable(table);
        storage::readTableRows(
            *snapshot, connection->dialect(), table, kBackupBatch,
            [&writer](const std::vector<storage::ValueRow>& rows) { writer.writeRows(rows); });
    }
    return writer.finish();
}

RestoreReport InfobaseManager::restore(const std::string& name, const std::filesystem::path& file,
                                       DataLossPolicy policy) {
    std::optional<Infobase> current;
    {
        const std::vector<Infobase> infobases = list();
        if (const Infobase* found = findInfobase(infobases, name)) {
            current = *found;
        }
    }
    RestoreReport report;
    report.backup = readBackup(file);
    const BackupHeader& header = report.backup.header;
    requireKnownModuleVersions(header, *modules_);
    report.replaces = current.has_value();
    if (current && policy == DataLossPolicy::Ask) {
        report.needsConfirmation = true;
        report.currentSize = size(name);
        return report;
    }

    Infobase target = current ? *current : newInfobase(name, header.locale);
    target.locale = header.locale;
    if (current) {
        requireUnlocked(target);
    } else if (server_->databaseExists(target.database)) {
        throw StorageError("В СУБД уже есть база \"" + target.database +
                           "\", которой нет в списке информационных баз. Удалите её или "
                           "выберите другое имя");
    }
    // Замена: копия разворачивается рядом и подменяет прежнюю базу только целиком (D-075).
    const std::string loaded = current ? restoreDatabaseName() : target.database;
    server_->createDatabase(loaded, {}, header.locale);
    bool previousDropped = false;
    try {
        {
            const auto connection = server_->connect(loaded);
            loadBackup(*connection, file, report.backup);
        }
        if (current) {
            replaceWith(target, loaded, previousDropped);
        } else {
            addRestored(target);
        }
    } catch (const std::exception&) {
        // Когда прежней базы уже нет, развёрнутая копия - единственные данные: её не трогать.
        if (!previousDropped) {
            try {
                server_->dropDatabase(loaded);
            } catch (const std::exception&) {
                // Сообщить важнее о первой ошибке.
            }
        }
        throw;
    }
    report.status = updateTables(target, DataLossPolicy::Ask, Mode::Check).status;
    return report;
}

InfobaseStatus InfobaseManager::update(const std::string& name, DataLossPolicy policy) {
    return updateTables(existing(name), policy, Mode::Update).status;
}

InfobaseStatus InfobaseManager::check(const std::string& name) {
    return updateTables(existing(name), DataLossPolicy::Ask, Mode::Check).status;
}

std::vector<InfobaseStatus> InfobaseManager::updateAll() {
    std::vector<InfobaseStatus> statuses;
    for (const Infobase& infobase : list()) {
        statuses.push_back(updateTables(infobase, DataLossPolicy::Ask, Mode::Update).status);
    }
    return statuses;
}

OpenedInfobases InfobaseManager::openAll(std::size_t poolSize) {
    OpenedInfobases opened;
    for (const Infobase& infobase : list()) {
        OpenedInfobase one = openOne(infobase, poolSize);
        if (one.infobase) {
            opened.infobases.push_back(std::move(one.infobase));
        }
        opened.statuses.push_back(std::move(one.status));
    }
    return opened;
}

OpenInfobase::OpenInfobase(Infobase infobase, std::shared_ptr<const Configuration> configuration,
                           std::unique_ptr<storage::Connection> lock,
                           ConnectionPool::Connect connect, std::size_t poolSize)
    : infobase_(std::move(infobase)), configuration_(std::move(configuration)),
      fingerprint_(protocol::schemaFingerprint(configuration_->schema)), lock_(std::move(lock)),
      pool_(std::move(connect), poolSize) {}

bool OpenInfobase::checkLock() noexcept {
    const std::lock_guard guard(lockMutex_);
    if (!lost_ && !lock_->isAlive()) {
        close();
    }
    return !lost_;
}

void OpenInfobase::close() noexcept {
    lost_ = true;
    pool_.close();
}

std::optional<OpenedInfobase> InfobaseManager::open(const std::string& name, std::size_t poolSize) {
    const std::vector<Infobase> infobases = list();
    const Infobase* infobase = findInfobase(infobases, name);
    if (infobase == nullptr) {
        return std::nullopt;
    }
    return openOne(*infobase, poolSize);
}

OpenedInfobase InfobaseManager::openOne(const Infobase& infobase, std::size_t poolSize) {
    Updated updated = updateTables(infobase, DataLossPolicy::Ask, Mode::Open);
    OpenedInfobase opened{std::move(updated.status), nullptr};
    // Ready здесь значит: реорганизация ничего бы не сделала.
    if (opened.status.state == InfobaseState::Ready) {
        auto connect = [server = server_, database = infobase.database] {
            auto connection = server->connect(database);
            connection->limitIdleTransactions(storage::kHandlerTimeLimit);
            return connection;
        };
        opened.infobase = std::make_unique<OpenInfobase>(
            infobase, opened.status.modules.configuration, std::move(updated.connection),
            std::move(connect), poolSize);
    }
    return opened;
}

std::unique_ptr<storage::Connection> InfobaseManager::lockServer() {
    // Блокировка таблиц в служебной базе: её не берёт больше никто.
    std::unique_ptr<storage::Connection> catalog = openCatalog(processConnectionName(delivery_));
    if (!catalog->tryLockTables()) {
        return nullptr;
    }
    return catalog;
}

std::optional<ServerProcess> InfobaseManager::runningServer() const {
    const std::optional<storage::DatabaseSession> holder =
        server_->tablesLockHolder(catalogDatabase_);
    if (!holder) {
        return std::nullopt;
    }
    ServerProcess process = parseConnectionName(holder->application);
    // "2026-12-20 10:15:03", часовой пояс подключения - UTC.
    std::string since = holder->since;
    if (const std::size_t space = since.find(' '); space != std::string::npos) {
        since[space] = 'T';
    }
    process.since = kernel::DateTime::parse(since + 'Z');
    return process;
}

bool InfobaseManager::isHeld(const Infobase& infobase) const {
    return server_->tablesLockHolder(infobase.database).has_value();
}

std::vector<storage::DeletedObject> InfobaseManager::deleted(const std::string& name) {
    const auto connection = server_->connect(existing(name).database);
    return storage::deletedObjects(*connection->begin(), connection->dialect());
}

std::vector<storage::DeletedObject> InfobaseManager::purgeDeleted(const std::string& name) {
    const auto connection = server_->connect(existing(name).database);
    const auto transaction = connection->begin();
    requireTablesLock(*transaction, name);
    std::vector<storage::DeletedObject> purged =
        storage::purgeDeleted(*transaction, connection->dialect());
    transaction->commit();
    return purged;
}

std::string InfobaseManager::setPassword(const std::string& name, const std::string& login,
                                         const std::string& password) {
    if (password.empty()) {
        throw StorageError("Пароль не может быть пустым");
    }
    const auto connection = server_->connect(existing(name).database);
    const auto transaction = connection->begin();
    if (!transaction->tableExists(storage::kPasswordTable) ||
        !transaction->tableExists(std::string(kernel::PlatformUser::kRecordName))) {
        throw StorageError("База " + name +
                           " не обновлена под версию сервера: platform_server update-infobase " +
                           name);
    }
    const std::vector<storage::Account> accounts =
        storage::findAccounts(*transaction, connection->dialect(), login);
    if (accounts.empty()) {
        throw StorageError("В базе " + name + " нет пользователя с логином «" + login + "»");
    }
    if (accounts.size() > 1) {
        throw StorageError("В базе " + name + " логин «" + login +
                           "» у нескольких пользователей: смените его лишним");
    }
    const storage::Account& account = accounts.front();
    if (account.id == kernel::kSystemUserId) {
        throw StorageError("Пользователь «Система» по сети не входит, пароль ему не нужен");
    }
    if (account.deleted) {
        throw StorageError("Пользователь «" + account.name + "» помечен на удаление");
    }
    storage::setPasswordHash(*transaction, connection->dialect(), account.id,
                             hashPassword(password));
    transaction->commit();
    return account.name;
}

std::vector<storage::DeletedColumn> InfobaseManager::deletedColumns(const std::string& name) {
    const auto connection = server_->connect(existing(name).database);
    const auto transaction = connection->begin();
    const auto configuration = configurationOf(name, *transaction, connection->dialect());
    return storage::deletedColumns(*transaction, connection->dialect(), configuration->schema);
}

storage::MoveCounts InfobaseManager::moveColumn(const std::string& name,
                                                const storage::ColumnMove& move,
                                                DataLossPolicy policy) {
    const auto connection = server_->connect(existing(name).database);
    const auto transaction = connection->begin();
    const auto configuration = configurationOf(name, *transaction, connection->dialect());
    if (policy == DataLossPolicy::Ask) {
        return storage::planMove(*transaction, connection->dialect(), configuration->schema, move);
    }
    requireTablesLock(*transaction, name);
    // Чтобы два администратора не переносили одновременно.
    transaction->lockDatabase();
    const storage::MoveCounts counts =
        storage::moveColumn(*transaction, connection->dialect(), configuration->schema, move,
                            kernel::kSystemUserId, configuration->handlers);
    transaction->commit();
    return counts;
}

DemoDataReport InfobaseManager::addDemoData(const std::string& name) {
    const auto connection = server_->connect(existing(name).database);
    const auto transaction = connection->begin();
    requireTablesLock(*transaction, name);
    const auto configuration = configurationOf(name, *transaction, connection->dialect());
    const std::vector<storage::AuthoredCommit> steps =
        configuration->demoData ? configuration->demoData(configuration->schema)
                                : std::vector<storage::AuthoredCommit>{};
    if (steps.empty() || steps.front().commit.changes.empty()) {
        throw StorageError("У модулей базы " + name + " нет демо-данных");
    }
    // Чтобы два администратора не добавили демо-данные одновременно.
    transaction->lockDatabase();
    storage::RecordStorage records(*transaction, connection->dialect(), configuration->schema);

    DemoDataReport report;
    const kernel::ChangeSet& first = steps.front().commit.changes.front();
    if (records.load(first.record, first.id).has_value()) {
        report.alreadyAdded = true;
        return report;
    }
    std::vector<std::pair<std::string, std::size_t>> created;
    for (const storage::AuthoredCommit& step : steps) {
        records.save(step.commit, step.user, configuration->handlers);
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

std::unique_ptr<storage::Connection> InfobaseManager::openCatalog(const std::string& application) {
    if (!server_->databaseExists(catalogDatabase_)) {
        server_->createDatabase(catalogDatabase_);
    }
    auto catalog = server_->connect(catalogDatabase_, application);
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

void InfobaseManager::requireUnlocked(const Infobase& infobase) {
    if (!server_->databaseExists(infobase.database)) {
        return;
    }
    // Подключение закрывается сразу после проверки: пока оно открыто, базу не удалить. Если базу
    // откроют после проверки, DROP DATABASE откажет сам.
    const auto connection = server_->connect(infobase.database);
    if (!connection->tryLockTables()) {
        throw busyError(infobase.name);
    }
}

void InfobaseManager::replaceWith(Infobase& infobase, const std::string& loaded,
                                  bool& previousDropped) {
    const auto catalog = openCatalog();
    const storage::SqlDialect& dialect = catalog->dialect();
    const auto transaction = catalog->begin();
    transaction->lockDatabase();
    const std::vector<Infobase> infobases = readInfobases(*transaction, dialect);
    const Infobase* listed = findInfobase(infobases, infobase.name);
    if (listed == nullptr || listed->database != infobase.database) {
        throw StorageError("Информационную базу \"" + infobase.name +
                           "\" изменили во время восстановления. Повторите команду");
    }
    requireUnlocked(infobase);
    transaction->query(dialect.updateByKeys(kInfobaseTable, {"locale"}, {"name"}),
                       {infobase.locale, infobase.name});
    if (server_->databaseExists(infobase.database)) {
        try {
            server_->dropDatabase(infobase.database);
        } catch (const storage::DatabaseInUse& error) {
            throw inUseError(infobase.name, error.sessions());
        }
        previousDropped = true;
    }
    try {
        server_->renameDatabase(loaded, infobase.database);
    } catch (const StorageError&) {
        // Прежней базы уже нет: список указывает на копию под временным именем.
        transaction->query(dialect.updateByKeys(kInfobaseTable, {"database_name"}, {"name"}),
                           {loaded, infobase.name});
        infobase.database = loaded;
    }
    transaction->commit();
}

void InfobaseManager::addRestored(const Infobase& infobase) {
    const auto catalog = openCatalog();
    const auto transaction = catalog->begin();
    transaction->lockDatabase();
    if (findInfobase(readInfobases(*transaction, catalog->dialect()), infobase.name) != nullptr) {
        throw StorageError("Информационная база \"" + infobase.name + "\" уже есть");
    }
    insertInfobase(*transaction, catalog->dialect(), infobase);
    transaction->commit();
}

std::shared_ptr<const Configuration>
InfobaseManager::configurationOf(const std::string& name, storage::Transaction& transaction,
                                 const storage::SqlDialect& dialect) const {
    ModuleSet modules = modules_->select(name, storage::storedModules(transaction, dialect));
    if (!modules.configuration) {
        throw StorageError(describeProblems(modules));
    }
    return std::move(modules.configuration);
}

InfobaseManager::Updated InfobaseManager::updateTables(const Infobase& infobase,
                                                       DataLossPolicy policy, Mode mode) {
    Updated updated{InfobaseStatus{infobase}, nullptr};
    InfobaseStatus& status = updated.status;
    try {
        updated.connection = server_->connect(infobase.database);
        storage::Connection& connection = *updated.connection;
        if (mode == Mode::Open && !connection.tryLockTables()) {
            status.state = InfobaseState::Busy;
            return updated;
        }
        const auto transaction = connection.begin();
        // Под блокировкой этого же подключения берётся без ожидания.
        if (!transaction->tryLockTables()) {
            status.state = InfobaseState::Busy;
            return updated;
        }
        const std::vector<std::string> stored =
            storage::storedModules(*transaction, connection.dialect());
        status.modules = modules_->select(infobase.name, stored);
        if (!status.modules.configuration) {
            status.state = InfobaseState::WrongModules;
            return updated;
        }
        const Configuration& configuration = *status.modules.configuration;
        storage::Target target = storage::targetOf(configuration.schema, configuration.modules);
        std::copy_if(stored.begin(), stored.end(), std::back_inserter(target.removedModules),
                     [&target](const std::string& module) {
                         return std::none_of(target.modules.begin(), target.modules.end(),
                                             [&module](const storage::ModuleUpdates& item) {
                                                 return item.module == module;
                                             });
                     });
        status.disabledModules = target.removedModules;
        status.report = storage::reorganize(*transaction, connection.dialect(), target);
        for (const storage::TableDifference& difference : status.report.differences) {
            status.differences.push_back(storage::describeDifference(difference));
        }
        if (!status.differences.empty()) {
            status.state = InfobaseState::TablesDiffer;
            return updated;
        }
        if (mode != Mode::Update &&
            (!status.report.actions.empty() || !status.report.losses.empty())) {
            // Транзакция не зафиксирована: все изменения откатятся.
            status.state = InfobaseState::NeedsUpdate;
            return updated;
        }
        const bool asks = !status.report.losses.empty() || !status.disabledModules.empty();
        if (asks && policy == DataLossPolicy::Ask) {
            // Транзакция не зафиксирована: все изменения откатятся.
            status.state = InfobaseState::NeedsConfirmation;
            return updated;
        }
        transaction->commit();
        status.state = InfobaseState::Ready;
    } catch (const std::exception& error) {
        status.state = InfobaseState::Failed;
        status.report = {};
        status.error = error.what();
    }
    return updated;
}

} // namespace platform::server
