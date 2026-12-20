#pragma once

#include <platform/storage/Connection.hpp>
#include <platform/storage/DatabaseEngine.hpp>

#include <memory>
#include <string>

namespace platform::storage {

// Сервер баз данных: создание, удаление и открытие баз. Любая неудача - StorageError.
class DatabaseServer {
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
    // Безвозвратно удаляет базу вместе с данными.
    virtual void dropDatabase(const std::string& name) const = 0;
    virtual std::unique_ptr<Connection> connect(const std::string& database) const = 0;
};

} // namespace platform::storage
