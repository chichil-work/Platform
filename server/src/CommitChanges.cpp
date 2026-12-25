#include "CommitChanges.hpp"

#include <platform/storage/AccessRights.hpp>
#include <platform/storage/Postponed.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>

namespace platform::server {

namespace {

// Изменения полей и строк и создание - право на изменение, пометка удаления - своё право.
void checkRights(const storage::AccessRights& rights, const kernel::Commit& commit) {
    for (const kernel::ChangeSet& changes : commit.changes) {
        const bool onlyDeletion = changes.deleted && changes.baseVersion != 0 &&
                                  changes.fields.empty() && changes.tableParts.empty();
        if (!onlyDeletion && !rights.canChange(changes.record)) {
            throw CommitForbidden("Нет права изменять записи " + changes.record);
        }
        if (changes.deleted && !rights.canMarkDeleted(changes.record)) {
            throw CommitForbidden("Нет права помечать на удаление записи " + changes.record);
        }
    }
}

// Прежний ответ, если пакет уже сохранён.
std::optional<std::vector<protocol::SavedRecord>>
replay(storage::RecordStorage& storage, const kernel::Commit& commit, const kernel::Uuid& user) {
    const std::vector<storage::CommittedRecord> journal = storage.committed(commit.id);
    if (journal.empty()) {
        // Пакета не было или он ничего не изменил: применить его ещё раз безопасно.
        return std::nullopt;
    }
    for (const storage::CommittedRecord& item : journal) {
        if (item.stamp.user != user) {
            throw CommitMismatch("Пакет с таким id сохранил другой пользователь");
        }
    }
    std::vector<protocol::SavedRecord> saved;
    saved.reserve(commit.changes.size());
    for (const kernel::ChangeSet& changes : commit.changes) {
        const auto found = std::find_if(
            journal.begin(), journal.end(), [&changes](const storage::CommittedRecord& item) {
                return item.record == changes.record && item.id == changes.id;
            });
        if (found != journal.end()) {
            saved.push_back({found->stamp.version, found->stamp});
        } else if (changes.baseVersion == 0) {
            throw CommitMismatch("Пакет с таким id уже сохранён, но без записи " + changes.record +
                                 " " + changes.id.toString());
        } else {
            // Запись тогда не изменилась.
            saved.push_back({changes.baseVersion});
        }
    }
    return saved;
}

std::vector<protocol::SavedRecord> commitOn(storage::Connection& connection,
                                            const kernel::Schema& schema, const kernel::Uuid& user,
                                            const kernel::Commit& commit,
                                            const std::vector<kernel::Uuid>& postponed) {
    const std::unique_ptr<storage::Transaction> transaction = connection.begin();
    checkRights(storage::loadAccessRights(*transaction, connection.dialect(), user), commit);
    // Повтор, присланный, пока первый пакет ещё сохраняется, ждёт его и находит в журнале.
    transaction->lockKey("commit " + commit.id.toString());
    storage::RecordStorage storage(*transaction, connection.dialect(), schema);
    if (std::optional<std::vector<protocol::SavedRecord>> previous =
            replay(storage, commit, user)) {
        return std::move(*previous);
    }

    const std::vector<kernel::Record> records = storage.save(commit, user);
    for (const kernel::Uuid& id : postponed) {
        storage::removePostponed(*transaction, connection.dialect(), user, id);
    }
    transaction->commit();
    std::vector<protocol::SavedRecord> saved;
    saved.reserve(records.size());
    for (std::size_t i = 0; i < records.size(); ++i) {
        const kernel::Record& record = records[i];
        if (record.version() == commit.changes[i].baseVersion) {
            saved.push_back({record.version()});
            continue;
        }
        const kernel::AuditInfo& audit = record.audit().value();
        saved.push_back({record.version(),
                         kernel::SaveStamp{record.version(), audit.updatedBy, audit.updatedAt}});
    }
    return saved;
}

} // namespace

std::vector<protocol::SavedRecord> commitChanges(ConnectionPool& pool, const kernel::Schema& schema,
                                                 const kernel::Uuid& user,
                                                 const kernel::Commit& commit,
                                                 const std::vector<kernel::Uuid>& postponed) {
    const ConnectionPool::Lease connection = pool.acquire();
    try {
        return commitOn(*connection, schema, user, commit, postponed);
    } catch (const storage::StorageError& error) {
        if (connection->isOpen()) {
            throw;
        }
        throw CommitUnknown(error.what());
    }
}

} // namespace platform::server
