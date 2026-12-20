#pragma once

#include <platform/storage/TableDefinition.hpp>

#include <optional>
#include <string>
#include <vector>

namespace platform::storage {

// Транзакция. Если объект уничтожен без commit(), все изменения откатываются.
// Должна быть уничтожена раньше подключения. Любая неудача - StorageError, после неё транзакцию
// можно только откатить.
class Transaction {
public:
    // Значения в текстовом виде, nullopt - NULL.
    using Row = std::vector<std::optional<std::string>>;

    virtual ~Transaction() = default;

    virtual void execute(const std::string& sql) = 0;
    virtual std::vector<Row> query(const std::string& sql) = 0;
    // Значения параметров передаются отдельно от SQL, поэтому любой текст в них безопасен.
    virtual std::vector<Row> query(const std::string& sql, const Row& parameters) = 0;
    virtual bool tableExists(const std::string& table) = 0;
    // Все таблицы базы, колонки в порядке создания.
    virtual std::vector<TableDefinition> readTables() = 0;

    // Ждёт, пока блокировку этой базы отпустят другие, и держит её до конца транзакции.
    // Действует только между теми, кто её вызывает.
    virtual void lockDatabase() = 0;
    // Пробует взять блокировку таблиц этой базы до конца транзакции, не дожидаясь (D-062).
    // false - её держит другое подключение: работающий сервер или команда администратора.
    // С lockDatabase не связана. Подключения из пула работающего сервера её не берут.
    virtual bool tryLockTables() = 0;
    // Проверяет внешние ключи сейчас, не дожидаясь конца транзакции.
    virtual void checkReferences() = 0;

    virtual void commit() = 0;
};

} // namespace platform::storage
