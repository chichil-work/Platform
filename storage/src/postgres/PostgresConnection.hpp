#pragma once

#include "PostgresDialect.hpp"
#include "Pqxx.hpp"
#include <platform/storage/Connection.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace platform::storage::postgres {

// Кодировка UTF-8, часовой пояс UTC.
class PostgresConnection : public Connection {
public:
    // connectionString - формат libpq: "host=... dbname=...". application - имя в pg_stat_activity,
    // PostgreSQL оставляет от него первые 63 байта.
    explicit PostgresConnection(const std::string& connectionString,
                                const std::string& application = "platform_server");

    std::string serverVersion() override;
    bool isAlive() noexcept override;
    bool isOpen() const noexcept override;
    const SqlDialect& dialect() const noexcept override;
    std::unique_ptr<Transaction> begin() override;
    std::unique_ptr<Transaction> beginSnapshot() override;
    bool tryLockTables() override;
    void limitIdleTransactions(std::chrono::milliseconds limit) override;
    void execute(const std::vector<std::string>& statements) override;

    pqxx::connection& native() noexcept;

private:
    pqxx::connection connection_;
    PostgresDialect dialect_;
};

} // namespace platform::storage::postgres
