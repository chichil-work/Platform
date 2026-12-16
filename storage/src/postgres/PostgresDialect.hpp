#pragma once

#include <platform/storage/SqlDialect.hpp>

#include <string>
#include <vector>

namespace platform::storage::postgres {

class PostgresDialect : public SqlDialect {
public:
    std::vector<std::string>
    createTables(const std::vector<TableDefinition>& tables) const override;
};

} // namespace platform::storage::postgres
