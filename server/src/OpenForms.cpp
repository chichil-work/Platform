#include "OpenForms.hpp"

#include <platform/storage/AccessRights.hpp>
#include <platform/storage/OpenForms.hpp>
#include <platform/storage/RecordStorage.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>

namespace platform::server {

namespace {

// Так вид формы записан в базе.
constexpr const char* kRecordKind = "record";
constexpr const char* kListKind = "list";

std::string kindText(protocol::FormKind kind) {
    return kind == protocol::FormKind::List ? kListKind : kRecordKind;
}

// nullopt, если такого вида или такого Record в этой сборке нет.
std::optional<protocol::Form> readForm(const kernel::Schema& schema,
                                       const storage::OpenForm& stored) {
    const auto record = schema.findRenamed(stored.record);
    if (!record) {
        return std::nullopt;
    }
    if (stored.kind == kRecordKind && stored.recordId) {
        return protocol::Form{protocol::FormKind::Record, record->name, stored.recordId};
    }
    if (stored.kind == kListKind) {
        return protocol::Form{protocol::FormKind::List, record->name};
    }
    return std::nullopt;
}

bool contains(const std::vector<protocol::Form>& forms, const protocol::Form& form) {
    return std::find(forms.begin(), forms.end(), form) != forms.end();
}

} // namespace

WorkspaceForms changeOpenForms(ConnectionPool& pool, const kernel::Schema& schema,
                               const kernel::Uuid& user, const protocol::FormChanges& changes) {
    const ConnectionPool::Lease connection = pool.acquire();
    const std::unique_ptr<storage::Transaction> transaction = connection->begin();
    const storage::SqlDialect& dialect = connection->dialect();
    // Устройства меняют список по очереди: иначе одна форма записалась бы дважды.
    transaction->lockKey("open_form " + user.toString());
    const storage::AccessRights rights = storage::loadAccessRights(*transaction, dialect, user);
    storage::RecordStorage records(*transaction, dialect, schema);
    const auto available = [&rights, &records](const protocol::Form& form) {
        return rights.canRead(form.record) &&
               (!form.id || records.version(form.record, *form.id) != 0);
    };

    WorkspaceForms result;
    for (const storage::OpenForm& stored : storage::findOpenForms(*transaction, dialect, user)) {
        const std::optional<protocol::Form> form = readForm(schema, stored);
        if (form && !contains(changes.closed, *form) && !contains(result.forms, *form) &&
            available(*form)) {
            result.forms.push_back(*form);
        } else {
            storage::removeOpenForm(*transaction, dialect, stored.id);
            result.changed = true;
        }
    }
    for (const protocol::Form& form : changes.opened) {
        if (result.forms.size() < protocol::kMaxOpenForms && !contains(result.forms, form) &&
            available(form)) {
            storage::addOpenForm(
                *transaction, dialect, user,
                {kernel::Uuid::generateV7(), kindText(form.kind), form.record, form.id});
            result.forms.push_back(form);
            result.changed = true;
        }
    }
    if (result.changed) {
        transaction->commit();
    }
    return result;
}

} // namespace platform::server
