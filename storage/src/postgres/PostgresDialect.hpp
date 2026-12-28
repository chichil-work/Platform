#pragma once

#include <platform/storage/SqlDialect.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace platform::storage::postgres {

class PostgresDialect : public SqlDialect {
public:
    DatabaseEngine engine() const noexcept override;
    std::vector<std::string>
    createTables(const std::vector<TableDefinition>& tables) const override;
    std::vector<std::string> renameTable(const TableDefinition& actual,
                                         const std::string& newName) const override;
    std::vector<std::string> dropTables(const std::vector<std::string>& tables) const override;
    std::vector<std::string> addColumn(const std::string& table,
                                       const ColumnDefinition& column) const override;
    std::vector<std::string> renameColumn(const std::string& table, const std::string& column,
                                          const std::string& newName) const override;
    std::vector<std::string>
    changeColumnType(const std::string& table, const std::string& column, const ColumnType& type,
                     const std::optional<std::string>& value) const override;
    std::vector<std::string> dropNotNull(const std::string& table,
                                         const std::string& column) const override;
    std::vector<std::string> dropColumn(const std::string& table,
                                        const std::string& column) const override;
    std::vector<std::string> createIndex(const std::string& table,
                                         const ColumnDefinition& column) const override;
    std::vector<std::string> dropIndex(const std::string& table,
                                       const std::string& column) const override;
    std::vector<std::string> addReference(const std::string& table,
                                          const ColumnDefinition& column) const override;
    std::vector<std::string> dropReference(const std::string& table,
                                           const std::string& column) const override;
    std::optional<Conversion> conversion(const std::string& column, const ColumnType& from,
                                         const ColumnType& to) const override;
    std::string insertRow(const std::string& table,
                          const std::vector<std::string>& columns) const override;
    std::string insertRows(const std::string& table, const std::vector<std::string>& columns,
                           std::size_t rowCount) const override;
    std::size_t maxParameters() const noexcept override;
    std::string updateRow(const std::string& table,
                          const std::vector<std::string>& columns) const override;
    std::string deleteRow(const std::string& table) const override;
    std::string selectRecord(const std::string& table, const std::vector<std::string>& columns,
                             RowLock lock) const override;
    std::string selectByIds(const std::string& table, const std::vector<std::string>& columns,
                            std::size_t count) const override;
    std::string selectByText(const std::string& table, const std::string& column) const override;
    std::string selectPartRows(const std::string& table,
                               const std::vector<std::string>& columns) const override;
    std::string selectList(const ListSelect& list) const override;
    std::string selectChanges() const override;
    std::string selectChangeValues() const override;
    std::string selectCommit() const override;
    std::string selectAccounts() const override;
    std::string selectUserRights() const override;
    std::string quoteName(std::string_view name) const override;
    std::string selectRows(const std::string& table, const std::vector<std::string>& columns,
                           const std::vector<std::string>& orderBy) const override;
    std::string selectByKeys(const std::string& table, const std::vector<std::string>& columns,
                             const std::vector<std::string>& keys) const override;
    std::string updateByKeys(const std::string& table, const std::vector<std::string>& columns,
                             const std::vector<std::string>& keys) const override;
    std::string deleteByKeys(const std::string& table,
                             const std::vector<std::string>& keys) const override;
    std::string filled(const std::string& column) const override;
    std::string changedBy(const std::string& column, const Conversion& conversion) const override;
    std::string dangling(const std::string& column, const std::string& table) const override;
    std::string countRows(const std::string& table, const std::string& condition) const override;
    std::string deleteRows(const std::string& table, const std::string& condition) const override;
    std::string clearColumn(const std::string& table, const std::string& column,
                            const std::string& condition) const override;
    std::string copyColumn(const std::string& table, const std::string& from,
                           const std::string& to) const override;
    std::optional<Conversion> moveValue(const ColumnDefinition& source,
                                        const ColumnDefinition& target) const override;
    std::string countMove(const MoveQuery& move) const override;
    std::string selectMove(const MoveQuery& move, bool tablePart) const override;
    std::optional<std::string> toText(const kernel::Value& value) const override;
    kernel::Value fromText(const std::optional<std::string>& text, ColumnKind kind) const override;
};

} // namespace platform::storage::postgres
