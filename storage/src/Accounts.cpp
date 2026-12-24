#include <platform/kernel/DateTime.hpp>
#include <platform/storage/Accounts.hpp>

#include <utility>
#include <variant>

namespace platform::storage {

std::vector<Account> findAccounts(Transaction& transaction, const SqlDialect& dialect,
                                  const std::string& login) {
    std::vector<Account> accounts;
    for (const Transaction::Row& row : transaction.query(dialect.selectAccounts(), {login})) {
        Account account{std::get<kernel::Uuid>(dialect.fromText(row.at(0), ColumnKind::Uuid)),
                        std::get<std::string>(dialect.fromText(row.at(1), ColumnKind::Text)),
                        std::get<bool>(dialect.fromText(row.at(2), ColumnKind::Boolean)),
                        row.at(3)};
        accounts.push_back(std::move(account));
    }
    return accounts;
}

std::vector<kernel::Uuid> findUsersByLogin(Transaction& transaction, const SqlDialect& dialect,
                                           const std::string& login) {
    std::vector<kernel::Uuid> users;
    for (const Transaction::Row& row : transaction.query(dialect.selectUsersByLogin(), {login})) {
        users.push_back(std::get<kernel::Uuid>(dialect.fromText(row.at(0), ColumnKind::Uuid)));
    }
    return users;
}

void setPasswordHash(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user,
                     const std::string& hash) {
    const std::optional<std::string> id = dialect.toText(user);
    transaction.query(dialect.deleteByKeys(kPasswordTable, {"user_id"}), {id});
    transaction.query(dialect.insertRow(kPasswordTable, {"user_id", "hash", "updated_at"}),
                      {id, hash, dialect.toText(kernel::DateTime::now())});
}

std::optional<std::string> findDraftKey(Transaction& transaction, const SqlDialect& dialect,
                                        const kernel::Uuid& user) {
    const std::vector<Transaction::Row> rows = transaction.query(
        dialect.selectByKeys(kDraftKeyTable, {"key"}, {"user_id"}), {dialect.toText(user)});
    return rows.empty() ? std::nullopt : rows.front().at(0);
}

void addDraftKey(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user,
                 const std::string& key) {
    transaction.query(dialect.insertRow(kDraftKeyTable, {"user_id", "key", "created_at"}),
                      {dialect.toText(user), key, dialect.toText(kernel::DateTime::now())});
}

} // namespace platform::storage
