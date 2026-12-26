#pragma once

#include <platform/storage/Export.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace platform::storage {

// Транзакция. Если объект уничтожен без commit(), все изменения откатываются.
// Должна быть уничтожена раньше подключения. Любая неудача - StorageError, после неё транзакцию
// можно только откатить.
class PLATFORM_STORAGE_EXPORT Transaction {
public:
    // Значения в текстовом виде, nullopt - NULL.
    using Row = std::vector<std::optional<std::string>>;

    virtual ~Transaction() = default;

    virtual void execute(const std::string& sql) = 0;
    virtual std::vector<Row> query(const std::string& sql) = 0;
    // Значения параметров передаются отдельно от SQL, поэтому любой текст в них безопасен.
    virtual std::vector<Row> query(const std::string& sql, const Row& parameters) = 0;
    // Строки запроса частями не больше batchSize: в памяти одна часть, а не весь результат.
    // Пока идёт чтение, другие запросы в этой транзакции выполнять нельзя.
    virtual void queryInBatches(const std::string& sql, std::size_t batchSize,
                                const std::function<void(const std::vector<Row>&)>& consume) = 0;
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
    // Не даёт перестроить, очистить или удалить таблицы до конца транзакции; читать и менять строки
    // другим можно. Ждёт, если таблицу перестраивают сейчас. В снимке вызывается до первого
    // запроса: таблицу, перестроенную после начала снимка, он увидел бы пустой (D-075).
    virtual void lockForReading(const std::vector<std::string>& tables) = 0;
    // Ждёт, пока блокировку с этим ключом отпустят другие, и держит её до конца транзакции.
    // Действует только между теми, кто её вызывает, с lockDatabase и tryLockTables не связана.
    virtual void lockKey(const std::string& key) = 0;
    // Проверяет внешние ключи сейчас, не дожидаясь конца транзакции. MissingReference, если
    // ссылка ведёт на запись, которой нет.
    virtual void checkReferences() = 0;

    // MissingReference, если ссылка ведёт на запись, которой нет.
    virtual void commit() = 0;
};

} // namespace platform::storage
