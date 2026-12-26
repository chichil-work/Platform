#pragma once

#include <platform/storage/Connection.hpp>
#include <platform/storage/DatabaseEngine.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/StorageError.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace platform::storage {

// Подключение к базе. Поля, которые СУБД не показывает этой учётной записи, пусты.
struct DatabaseSession {
    int process = 0;         // номер процесса СУБД
    std::string application; // имя программы, см. DatabaseServer::connect
    std::string user;
    std::string address; // пусто - подключение с этой же машины через сокет, или адрес скрыт
    std::string since;   // "2026-12-20 10:15:03"
};

// База не удалена: к ней подключены. sessions пуст, если подключения успели закрыться.
class PLATFORM_STORAGE_EXPORT DatabaseInUse : public StorageError {
public:
    DatabaseInUse(const std::string& message, std::vector<DatabaseSession> sessions)
        : StorageError(message), sessions_(std::move(sessions)) {}

    const std::vector<DatabaseSession>& sessions() const noexcept { return sessions_; }

private:
    std::vector<DatabaseSession> sessions_;
};

// Сервер баз данных: создание, удаление и открытие баз. Любая неудача - StorageError.
class PLATFORM_STORAGE_EXPORT DatabaseServer {
public:
    // Подключается при первом обращении, а не здесь.
    // PostgreSql: адрес в формате libpq без dbname, "host=... user=...". Пустая строка - сервер на
    // этой же машине. Вид postgres://... не поддерживается. Учётной записи нужно право CREATEDB.
    static std::unique_ptr<DatabaseServer> create(DatabaseEngine engine,
                                                  const std::string& address);

    virtual ~DatabaseServer() = default;

    // Название и версия СУБД: "PostgreSQL 16.4".
    virtual std::string version() const = 0;

    // Имя базы - по правилам kernel::isValidName.
    virtual bool databaseExists(const std::string& name) const = 0;
    // Пустая база или, если задан templateDatabase, её копия. К шаблону никто не должен быть
    // подключён. locale - язык сортировки ICU, например "ru-RU" (D-069); пусто - правила СУБД
    // по умолчанию. Язык задаётся только без шаблона; неизвестный язык - ошибка.
    virtual void createDatabase(const std::string& name, const std::string& templateDatabase = {},
                                const std::string& locale = {}) const = 0;
    // Размер базы на диске, байт.
    virtual std::uint64_t databaseSize(const std::string& name) const = 0;
    // Безвозвратно удаляет базу вместе с данными. Если к ней кто-то подключён, не удаляет:
    // DatabaseInUse со списком подключений.
    virtual void dropDatabase(const std::string& name) const = 0;
    // К базе никто не должен быть подключён; имя newName должно быть свободно.
    virtual void renameDatabase(const std::string& name, const std::string& newName) const = 0;
    // application - под каким именем подключение видно в СУБД.
    virtual std::unique_ptr<Connection>
    connect(const std::string& database,
            const std::string& application = "platform_server") const = 0;
    // Кто держит блокировку Connection::tryLockTables базы database. nullopt - никто, или такой
    // базы нет.
    virtual std::optional<DatabaseSession> tablesLockHolder(const std::string& database) const = 0;
};

} // namespace platform::storage
