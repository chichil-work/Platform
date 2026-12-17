#pragma once

#include <platform/storage/SqlDialect.hpp>

#include <optional>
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
    std::string insertRow(const std::string& table,
                          const std::vector<std::string>& columns) const override;
    std::string updateRow(const std::string& table,
                          const std::vector<std::string>& columns) const override;
    std::string deleteRow(const std::string& table) const override;
    std::string selectRecord(const std::string& table, const std::vector<std::string>& columns,
                             RowLock lock) const override;
    std::string selectPartRows(const std::string& table,
                               const std::vector<std::string>& columns) const override;
    std::string selectChanges() const override;
    std::string selectChangeValues() const override;
    std::optional<std::string> toText(const kernel::Value& value) const override;
    kernel::Value fromText(const std::optional<std::string>& text, ColumnKind kind) const override;
};

} // namespace platform::storage::postgres
