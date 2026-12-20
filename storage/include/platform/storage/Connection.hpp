#pragma once

#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <memory>
#include <string>
#include <vector>

namespace platform::storage {

// Подключение к одной базе. Любая неудача - StorageError.
class Connection {
public:
    virtual ~Connection() = default;

    // Название и версия СУБД: "PostgreSQL 16.4".
    virtual std::string serverVersion() = 0;
    virtual const SqlDialect& dialect() const noexcept = 0;

    // Одновременно на подключении может быть только одна транзакция.
    virtual std::unique_ptr<Transaction> begin() = 0;
    // Пробует взять ту же блокировку, что Transaction::tryLockTables, но до закрытия
    // подключения. false - её держит другое подключение. Транзакции этого же подключения
    // её получают.
    virtual bool tryLockTables() = 0;
    // Выполняет команды в одной транзакции: либо все, либо ни одной.
    virtual void execute(const std::vector<std::string>& statements) = 0;
};

} // namespace platform::storage
