#include <platform/storage/Postponed.hpp>

#include <algorithm>
#include <tuple>
#include <utility>
#include <variant>

namespace platform::storage {

std::vector<PostponedRow> findPostponed(Transaction& transaction, const SqlDialect& dialect,
                                        const kernel::Uuid& user) {
    const std::string select = dialect.selectByKeys(
        kPostponedTable, {"id", "record", "record_id", "postponed_at"}, {"user_id"});
    std::vector<PostponedRow> rows;
    for (const Transaction::Row& row : transaction.query(select, {dialect.toText(user)})) {
        rows.push_back(
            {std::get<kernel::Uuid>(dialect.fromText(row.at(0), ColumnKind::Uuid)),
             row.at(1).value(),
             std::get<kernel::Uuid>(dialect.fromText(row.at(2), ColumnKind::Uuid)),
             std::get<kernel::DateTime>(dialect.fromText(row.at(3), ColumnKind::DateTime))});
    }
    std::sort(rows.begin(), rows.end(), [](const PostponedRow& left, const PostponedRow& right) {
        return std::tie(left.time, left.id) < std::tie(right.time, right.id);
    });
    return rows;
}

std::optional<std::string> findPostponedContent(Transaction& transaction, const SqlDialect& dialect,
                                                const kernel::Uuid& user, const kernel::Uuid& id) {
    const std::vector<Transaction::Row> rows =
        transaction.query(dialect.selectByKeys(kPostponedTable, {"content"}, {"id", "user_id"}),
                          {dialect.toText(id), dialect.toText(user)});
    return rows.empty() ? std::nullopt : rows.front().at(0);
}

void addPostponed(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user,
                  const PostponedRow& row, const std::string& content) {
    transaction.query(dialect.insertRow(kPostponedTable, {"id", "user_id", "record", "record_id",
                                                          "postponed_at", "content"}),
                      {dialect.toText(row.id), dialect.toText(user), row.record,
                       dialect.toText(row.recordId), dialect.toText(row.time), content});
}

void removePostponed(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user,
                     const kernel::Uuid& id) {
    transaction.query(dialect.deleteByKeys(kPostponedTable, {"id", "user_id"}),
                      {dialect.toText(id), dialect.toText(user)});
}

} // namespace platform::storage
