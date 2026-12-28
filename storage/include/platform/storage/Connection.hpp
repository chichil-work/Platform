#pragma once

#include <platform/storage/Export.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace platform::storage {

// Подключение к одной базе. Любая неудача - StorageError.
class PLATFORM_STORAGE_EXPORT Connection {
public:
    virtual ~Connection() = default;

    // Название и версия СУБД: "PostgreSQL 16.4".
    virtual std::string serverVersion() = 0;
    // false - подключение оборвано. Обращается к СУБД, поэтому не во время транзакции; не
    // бросает (D-082).
    virtual bool isAlive() noexcept = 0;
    // false - обрыв уже замечен. К СУБД не обращается.
    virtual bool isOpen() const noexcept = 0;
    virtual const SqlDialect& dialect() const noexcept = 0;

    // Одновременно на подключении может быть только одна транзакция.
    virtual std::unique_ptr<Transaction> begin() = 0;
    // Транзакция только для чтения: все запросы видят базу на один момент, сделанные после него
    // изменения других подключений не видны (D-075). Блокировок не берёт.
    virtual std::unique_ptr<Transaction> beginSnapshot() = 0;
    // Пробует взять ту же блокировку, что Transaction::tryLockTables, но до закрытия
    // подключения. false - её держит другое подключение. Транзакции этого же подключения
    // её получают.
    virtual bool tryLockTables() = 0;
    // Транзакцию, которая простоит без запросов дольше limit, СУБД отменит вместе с подключением:
    // зависший обработчик модуля не держит блокировки вечно (D-119). До закрытия подключения.
    virtual void limitIdleTransactions(std::chrono::milliseconds limit) = 0;
    // Выполняет команды в одной транзакции: либо все, либо ни одной.
    virtual void execute(const std::vector<std::string>& statements) = 0;
};

} // namespace platform::storage
