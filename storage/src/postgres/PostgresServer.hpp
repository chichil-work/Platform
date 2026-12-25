#pragma once

#include <platform/storage/DatabaseServer.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace platform::storage::postgres {

class PostgresServer : public DatabaseServer {
public:
    explicit PostgresServer(std::string address);

    std::string version() const override;
    bool databaseExists(const std::string& name) const override;
    void createDatabase(const std::string& name, const std::string& templateDatabase = {},
                        const std::string& locale = {}) const override;
    std::uint64_t databaseSize(const std::string& name) const override;
    void dropDatabase(const std::string& name) const override;
    void renameDatabase(const std::string& name, const std::string& newName) const override;
    std::unique_ptr<Connection>
    connect(const std::string& database,
            const std::string& application = "platform_server") const override;
    std::optional<DatabaseSession> tablesLockHolder(const std::string& database) const override;

private:
    std::string connectionString(const std::string& database) const;

    std::string address_;
};

} // namespace platform::storage::postgres
