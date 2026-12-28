#pragma once

#include "BackupFile.hpp"
#include "ConnectionPool.hpp"
#include "InfobaseModules.hpp"
#include "LoginAttempts.hpp"
#include "ServerProcess.hpp"
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/storage/ColumnMove.hpp>
#include <platform/storage/DatabaseServer.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/Reorganization.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace platform::server {

// Информационная база: отдельная база данных со своими пользователями и данными.
struct Infobase {
    std::string name;
    storage::DatabaseEngine engine = storage::DatabaseEngine::PostgreSql;
    // Имя базы в СУБД.
    std::string database;
    // Язык сортировки ICU (D-069). Пусто - база старше этой настройки и сортирует по правилам
    // СУБД.
    std::string locale = {};
};

// Язык новой базы, если он не задан.
constexpr const char* kDefaultLocale = "ru-RU";

// Служебная база со списком информационных баз.
constexpr const char* kDefaultCatalog = "platform_catalog";

enum class InfobaseState {
    // Таблицы в порядке, с базой можно работать.
    Ready,
    // Смена типа изменит значения (D-052) или выключаются модули (D-116), и это ждёт
    // подтверждения. База не изменена.
    NeedsConfirmation,
    // После реорганизации таблицы не совпали с описанием Record: ошибка платформы.
    // База не изменена.
    TablesDiffer,
    // Реорганизация не удалась. База не изменена.
    Failed,
    // Таблицы заблокированы работающим сервером или командой администратора (D-062). База не
    // изменена.
    Busy,
    // Только при проверке и открытии сервером: таблицы не совпадают с кодом, их меняет
    // администратор командой update-infobase (D-072). В отчёте - что она сделает. База не
    // изменена.
    NeedsUpdate,
    // Набор модулей базы не собрать (D-089, D-116), причины - в modules.problems. База не
    // изменена.
    WrongModules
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
    // Набор модулей базы. Пуст, если до него не дошло.
    ModuleSet modules = {};
    // Модули, которые записаны в базе, но в наборе их нет: реорганизация их выключает.
    std::vector<std::string> disabledModules = {};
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

// Что сделала или сделает команда restore-infobase.
struct RestoreReport {
    // Паспорт и содержимое копии. Файл проверен целиком.
    BackupContents backup;
    // База с таким именем уже есть: её данные заменяются копией.
    bool replaces = false;
    // Замена ждёт подтверждения, база не изменена.
    bool needsConfirmation = false;
    // Только при needsConfirmation: размер текущей базы, nullopt - самой базы в СУБД нет.
    std::optional<std::uint64_t> currentSize;
    // После восстановления: готова ли база или ей нужно обновление (D-072). Таблицы не меняются.
    InfobaseStatus status = {};
};

// Информационная база, которую открыл работающий сервер (D-061): всё, что относится к ней одной.
// Пока объект жив и не потерял связь, таблицы базы заблокированы, и команды, которые их меняют,
// отказывают (D-062).
class OpenInfobase {
public:
    OpenInfobase(Infobase infobase, std::shared_ptr<const Configuration> configuration,
                 std::unique_ptr<storage::Connection> lock, ConnectionPool::Connect connect,
                 std::size_t poolSize);

    const Infobase& infobase() const noexcept { return infobase_; }
    // Схема модулей базы. Пока база открыта, набор не меняется (D-116).
    const kernel::Schema& schema() const noexcept { return configuration_->schema; }
    const Configuration& configuration() const noexcept { return *configuration_; }
    // Её отпечаток (D-064).
    const std::string& fingerprint() const noexcept { return fingerprint_; }
    // Номер этого открытия (D-093): у каждого следующего он другой и нигде не хранится.
    const kernel::Uuid& opening() const noexcept { return opening_; }
    ConnectionPool& pool() noexcept { return pool_; }
    std::size_t poolSize() const noexcept { return pool_.size(); }
    LoginAttempts& loginAttempts() noexcept { return loginAttempts_; }

    // Проверяет подключение с блокировкой таблиц. false - блокировка потеряна вместе с ним
    // (D-082): пул закрыт, и так будет всегда. Можно из разных потоков.
    bool checkLock() noexcept;
    // База больше не обслуживается, как при потере блокировки. Сама блокировка отпускается вместе
    // с объектом: начатые запросы ещё могут выполняться.
    void close() noexcept;
    // Без обращения к СУБД.
    bool isLost() const noexcept { return lost_; }

private:
    Infobase infobase_;
    std::shared_ptr<const Configuration> configuration_;
    std::string fingerprint_;
    const kernel::Uuid opening_ = kernel::Uuid::generateV7();
    LoginAttempts loginAttempts_;
    // Держит блокировку таблиц. Закрывается после пула.
    std::unique_ptr<storage::Connection> lock_;
    ConnectionPool pool_;
    // Подключение с блокировкой одновременно проверяет один поток.
    std::mutex lockMutex_;
    std::atomic<bool> lost_ = false;
};

// Что открыл сервер при запуске.
struct OpenedInfobases {
    // Все базы списка.
    std::vector<InfobaseStatus> statuses;
    // Только готовые.
    std::vector<std::unique_ptr<OpenInfobase>> infobases;
};

// Попытка открыть одну базу.
struct OpenedInfobase {
    InfobaseStatus status;
    // nullptr, если база не готова.
    std::unique_ptr<OpenInfobase> infobase;
};

// Создаёт информационные базы, ведёт их список и реорганизует таблицы.
// Список хранится в служебной базе, она создаётся при первом обращении.
// Любая неудача - storage::StorageError.
class InfobaseManager {
public:
    // delivery - версия поставки, она видна в status и в копиях. Пусто - сборка разработчика.
    InfobaseManager(std::unique_ptr<storage::DatabaseServer> server,
                    std::unique_ptr<const InfobaseModules> modules,
                    std::string catalogDatabase = kDefaultCatalog, std::string delivery = {});

    // По алфавиту.
    std::vector<Infobase> list();

    // Новая база с таблицами своих модулей (D-116) и языком сортировки ICU, например "en-US"
    // (D-069). Если что-то не удалось, от неё ничего не остаётся.
    void create(const std::string& name, const std::string& locale = kDefaultLocale);

    // Размер базы в СУБД, байт. nullopt - самой базы в СУБД уже нет, в списке осталось только
    // имя. StorageError, если такой информационной базы нет.
    std::optional<std::uint64_t> size(const std::string& name);
    // Удаляет базу и убирает её из списка (D-074): либо всё, либо ничего. Базу, которую держит
    // работающий сервер или другая команда, не удаляет - StorageError. Если самой базы в СУБД уже
    // нет, только убирает имя из списка.
    void drop(const std::string& name);
    // Резервная копия базы в файл (D-075): все таблицы на один момент, в том числе на открытой
    // базе и на базе, которой нужно обновление. Таблицы не меняет, блокировок не берёт.
    // BackupError, если файл уже есть или его не записать; StorageError - ошибка базы.
    BackupContents backup(const std::string& name, const std::filesystem::path& file);
    // Восстанавливает базу из копии (D-075). Файл проверяется целиком до любых изменений; копию
    // более новой версии модуля не принимает. Нет такой базы - создаёт её. Есть - с Ask только
    // сообщает, что будет заменено; с Allow заменяет, если базу не держит работающий сервер. Копия
    // разворачивается во временную базу СУБД и подменяет прежнюю: при любой ошибке прежняя цела.
    RestoreReport restore(const std::string& name, const std::filesystem::path& file,
                          DataLossPolicy policy);

    // Реорганизует таблицы под нынешний набор модулей базы. Ошибка самой реорганизации - это
    // состояние Failed, а не исключение.
    InfobaseStatus update(const std::string& name, DataLossPolicy policy);
    // Все базы. Неудача одной не мешает остальным.
    std::vector<InfobaseStatus> updateAll();
    // Состояние базы без изменений: Ready, если update ничего бы не сделал, иначе NeedsUpdate или
    // другое закрытое состояние (D-084). Блокировку таблиц после себя не оставляет. StorageError,
    // если такой базы нет.
    InfobaseStatus check(const std::string& name);
    // Проверяет все базы, ничего в них не меняя, и открывает те, чьи таблицы совпадают с набором:
    // блокирует их таблицы и создаёт пул из poolSize подключений (D-072). Остальные - NeedsUpdate
    // или другое закрытое состояние. Открытые базы могут пережить InfobaseManager.
    OpenedInfobases openAll(std::size_t poolSize);
    // То же с одной базой, для клиента, который пришёл к закрытой (D-072). nullopt - базы нет в
    // списке.
    std::optional<OpenedInfobase> open(const std::string& name, std::size_t poolSize);

    // Блокировка списка баз до закрытия подключения: на одном списке работает один сервер
    // (D-072). nullptr - её держит другой процесс platform_server run.
    std::unique_ptr<storage::Connection> lockServer();
    // Кто держит эту блокировку. nullopt - никто: сервер не запущен.
    std::optional<ServerProcess> runningServer() const;
    // Базу держит работающий сервер или команда, которая сейчас меняет её таблицы.
    bool isHeld(const Infobase& infobase) const;

    // Удалённые колонки и таблицы базы (D-050). База не меняется.
    std::vector<storage::DeletedObject> deleted(const std::string& name);
    // Удаляет их окончательно. Возвращает, что удалено.
    std::vector<storage::DeletedObject> purgeDeleted(const std::string& name);

    // Пароль пользователя с логином login (D-065). Возвращает имя пользователя. Можно и при
    // работающем сервере: меняется только строка пароля. StorageError - нет такого пользователя,
    // это Система, он помечен на удаление, пароль пуст или база не обновлена под эту версию.
    std::string setPassword(const std::string& name, const std::string& login,
                            const std::string& password);

    // Удалённые колонки базы с полями для переноса (D-052).
    std::vector<storage::DeletedColumn> deletedColumns(const std::string& name);
    // Перенос значений удалённой колонки в поле (D-052, D-057): Ask - только посчитать, Allow -
    // перенести от имени Системы. Таблицы должны быть приведены к описанию, см. update.
    storage::MoveCounts moveColumn(const std::string& name, const storage::ColumnMove& move,
                                   DataLossPolicy policy);

    // Сохраняет демо-данные модулей базы обычным сохранением, все вместе или ничего. Уже есть ли
    // они, узнаёт по первой записи. Таблицы должны быть приведены к описанию, см. update.
    // StorageError, если у модулей нет демо-данных или сохранить не удалось.
    DemoDataReport addDemoData(const std::string& name);

private:
    struct Updated {
        InfobaseStatus status;
        // Подключение, на котором шла реорганизация. nullptr - подключиться не удалось.
        std::unique_ptr<storage::Connection> connection;
    };

    // Update - реорганизовать. Check - только узнать, нужно ли это. Open - то же, взяв
    // блокировку таблиц до закрытия подключения (D-072).
    enum class Mode { Update, Check, Open };

    // StorageError, если такой базы нет.
    Infobase existing(const std::string& name);
    // Не задан application - обычное имя подключения.
    std::unique_ptr<storage::Connection>
    openCatalog(const std::string& application = "platform_server");
    OpenedInfobase openOne(const Infobase& infobase, std::size_t poolSize);
    // StorageError, если таблицы базы держит работающий сервер или другая команда.
    void requireUnlocked(const Infobase& infobase);
    // Удаляет прежнюю базу и даёт её имя в СУБД развёрнутой копии loaded, меняет язык в списке.
    // Если переименовать не удалось, список указывает на loaded.
    void replaceWith(Infobase& infobase, const std::string& loaded, bool& previousDropped);
    // Добавляет в список новую базу, уже развёрнутую из копии.
    void addRestored(const Infobase& infobase);
    Updated updateTables(const Infobase& infobase, DataLossPolicy policy, Mode mode);
    // Модули, с которыми работает база. StorageError, если набор не собрать.
    std::shared_ptr<const Configuration> configurationOf(const std::string& name,
                                                         storage::Transaction& transaction,
                                                         const storage::SqlDialect& dialect) const;

    // Общий с пулами открытых баз.
    std::shared_ptr<storage::DatabaseServer> server_;
    std::unique_ptr<const InfobaseModules> modules_;
    std::string catalogDatabase_;
    std::string delivery_;
};

} // namespace platform::server
