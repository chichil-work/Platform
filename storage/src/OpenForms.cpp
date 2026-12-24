#include <platform/storage/OpenForms.hpp>

#include <algorithm>
#include <utility>
#include <variant>

namespace platform::storage {

std::vector<OpenForm> findOpenForms(Transaction& transaction, const SqlDialect& dialect,
                                    const kernel::Uuid& user) {
    const auto readUuid = [&dialect](const std::optional<std::string>& text) {
        return std::get<kernel::Uuid>(dialect.fromText(text, ColumnKind::Uuid));
    };
    const std::string select =
        dialect.selectByKeys(kOpenFormTable, {"id", "kind", "record", "record_id"}, {"user_id"});
    std::vector<OpenForm> forms;
    for (const Transaction::Row& row : transaction.query(select, {dialect.toText(user)})) {
        OpenForm form{readUuid(row.at(0)), row.at(1).value(), row.at(2).value()};
        if (row.at(3)) {
            form.recordId = readUuid(row.at(3));
        }
        forms.push_back(std::move(form));
    }
    std::sort(forms.begin(), forms.end(),
              [](const OpenForm& left, const OpenForm& right) { return left.id < right.id; });
    return forms;
}

void addOpenForm(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user,
                 const OpenForm& form) {
    std::optional<std::string> recordId;
    if (form.recordId) {
        recordId = dialect.toText(*form.recordId);
    }
    transaction.query(
        dialect.insertRow(kOpenFormTable, {"id", "user_id", "kind", "record", "record_id"}),
        {dialect.toText(form.id), dialect.toText(user), form.kind, form.record, recordId});
}

void removeOpenForm(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& id) {
    transaction.query(dialect.deleteByKeys(kOpenFormTable, {"id"}), {dialect.toText(id)});
}

} // namespace platform::storage
