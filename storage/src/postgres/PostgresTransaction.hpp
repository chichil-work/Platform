#pragma once

#include "Pqxx.hpp"
#include <platform/storage/Transaction.hpp>

#include <string>
#include <vector>

namespace platform::storage::postgres {

// Блокировка таблиц базы (D-062). Число произвольное, но одно у всех сборок платформы и не
// совпадает с блокировкой lockDatabase.
constexpr long long kTablesLockKey = 7305812948;

class PostgresTransaction : public Transaction {
public:
    explicit PostgresTransaction(pqxx::connection& connection);

    void execute(const std::string& sql) override;
    std::vector<Row> query(const std::string& sql) override;
    std::vector<Row> query(const std::string& sql, const Row& parameters) override;
    bool tableExists(const std::string& table) override;
    std::vector<TableDefinition> readTables() override;
    void lockDatabase() override;
    bool tryLockTables() override;
    void checkReferences() override;
    void commit() override;

private:
    pqxx::work work_;
};

} // namespace platform::storage::postgres
