#include <platform/kernel/PlatformModule.hpp>
#include <platform/storage/AccessRights.hpp>

#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace platform::storage {

namespace {

// Пустое значение - права нет.
bool flag(const SqlDialect& dialect, const std::optional<std::string>& text) {
    const kernel::Value value = dialect.fromText(text, ColumnKind::Boolean);
    const bool* set = std::get_if<bool>(&value);
    return set != nullptr && *set;
}

} // namespace

AccessRights::AccessRights(bool administrator,
                           std::map<std::string, RecordRights, std::less<>> records)
    : administrator_(administrator), records_(std::move(records)) {}

bool AccessRights::isAdministrator() const noexcept {
    return administrator_;
}

bool AccessRights::canRead(std::string_view record) const {
    return administrator_ || find(record).read;
}

bool AccessRights::canChange(std::string_view record) const {
    if (administrator_) {
        return true;
    }
    const RecordRights rights = find(record);
    return !isAccountRecord(record) && rights.read && rights.change;
}

bool AccessRights::canMarkDeleted(std::string_view record) const {
    if (administrator_) {
        return true;
    }
    const RecordRights rights = find(record);
    return !isAccountRecord(record) && rights.read && rights.markDeleted;
}

RecordRights AccessRights::find(std::string_view record) const {
    const auto found = records_.find(record);
    return found != records_.end() ? found->second : RecordRights{};
}

bool AccessRights::isAccountRecord(std::string_view record) noexcept {
    return record == kernel::PlatformUser::kRecordName ||
           record == kernel::PlatformRole::kRecordName;
}

AccessRights loadAccessRights(Transaction& transaction, const SqlDialect& dialect,
                              const kernel::Uuid& user) {
    bool administrator = false;
    std::map<std::string, RecordRights, std::less<>> records;
    for (const Transaction::Row& row :
         transaction.query(dialect.selectUserRights(), {dialect.toText(user)})) {
        if (std::get<kernel::Uuid>(dialect.fromText(row.at(0), ColumnKind::Uuid)) ==
            kernel::kInfobaseAdministratorRoleId) {
            administrator = true;
        }
        if (!row.at(1)) {
            continue;
        }
        RecordRights& rights = records[*row.at(1)];
        rights.read = rights.read || flag(dialect, row.at(2));
        rights.change = rights.change || flag(dialect, row.at(3));
        rights.markDeleted = rights.markDeleted || flag(dialect, row.at(4));
    }
    return {administrator, std::move(records)};
}

} // namespace platform::storage
