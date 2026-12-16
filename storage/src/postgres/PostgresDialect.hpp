#pragma once

#include <platform/storage/SqlDialect.hpp>

#include <string>
#include <vector>

namespace platform::storage::postgres {

class PostgresDialect : public SqlDialect {
public:
    DatabaseEngine engine() const noexcept override;
    std::vector<std::string>
    createTables(const std::vector<TableDefinition>& tables) const override;
    std::vector<std::string> dropTable(const std::string& table) const override;
    std::vector<std::string> addColumn(const std::string& table,
                                       const ColumnDefinition& column) const override;
    std::vector<std::string> renameColumn(const std::string& table, const std::string& column,
                                          const std::string& newName) const override;
    std::vector<std::string> changeColumnType(const std::string& table, const std::string& column,
                                              const ColumnType& type) const override;
    std::vector<std::string> dropColumn(const std::string& table,
                                        const std::string& column) const override;
};

} // namespace platform::storage::postgres
