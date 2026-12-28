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

// Сколько раз пробовать пакет, который СУБД отменяет из-за взаимной блокировки.
constexpr int kDeadlockAttempts = 3;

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

// Запись целиком, если читать её пользователь вправе: право изменять даётся отдельно.
std::optional<kernel::RecordSnapshot> snapshotFor(const storage::AccessRights& rights,
                                                  const kernel::Record& record) {
    if (!rights.canRead(record.descriptor().name)) {
        return std::nullopt;
    }
    return record.toSnapshot();
}

// Прежний ответ, если пакет уже сохранён.
std::optional<std::vector<protocol::SavedRecord>> replay(storage::RecordStorage& storage,
                                                         const storage::AccessRights& rights,
                                                         const kernel::Commit& commit,
                                                         const kernel::Uuid& user) {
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
            // Менял ли запись обработчик, в журнале не видно, поэтому она отдаётся целиком.
            const std::optional<kernel::Record> stored =
                storage.loadVersion(changes.record, changes.id, found->stamp.version);
            saved.push_back({found->stamp.version, found->stamp,
                             stored ? snapshotFor(rights, *stored) : std::nullopt});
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
                                            const Configuration& configuration,
                                            const kernel::Uuid& user, const kernel::Commit& commit,
                                            const std::vector<kernel::Uuid>& postponed) {
    const std::unique_ptr<storage::Transaction> transaction = connection.begin();
    const storage::AccessRights rights =
        storage::loadAccessRights(*transaction, connection.dialect(), user);
    checkRights(rights, commit);
    // Повтор, присланный, пока первый пакет ещё сохраняется, ждёт его и находит в журнале.
    transaction->lockKey("commit " + commit.id.toString());
    storage::RecordStorage storage(*transaction, connection.dialect(), configuration.schema);
    if (std::optional<std::vector<protocol::SavedRecord>> previous =
            replay(storage, rights, commit, user)) {
        return std::move(*previous);
    }

    const std::vector<storage::StoredRecord> records =
        storage.save(commit, user, configuration.handlers);
    for (const kernel::Uuid& id : postponed) {
        storage::removePostponed(*transaction, connection.dialect(), user, id);
    }
    transaction->commit();
    std::vector<protocol::SavedRecord> saved;
    saved.reserve(records.size());
    for (std::size_t i = 0; i < records.size(); ++i) {
        const kernel::Record& record = records[i].record;
        protocol::SavedRecord& item = saved.emplace_back();
        item.version = record.version();
        if (record.version() != commit.changes[i].baseVersion) {
            const kernel::AuditInfo& audit = record.audit().value();
            item.stamp = kernel::SaveStamp{record.version(), audit.updatedBy, audit.updatedAt};
        }
        if (records[i].changedByModule) {
            item.snapshot = snapshotFor(rights, record);
        }
    }
    return saved;
}

} // namespace

std::vector<protocol::SavedRecord>
commitChanges(ConnectionPool& pool, const Configuration& configuration, const kernel::Uuid& user,
              const kernel::Commit& commit, const std::vector<kernel::Uuid>& postponed) {
    const ConnectionPool::Lease connection = pool.acquire();
    try {
        for (int attempt = 1; attempt < kDeadlockAttempts; ++attempt) {
            try {
                return commitOn(*connection, configuration, user, commit, postponed);
            } catch (const storage::Deadlock&) {
                // Отменённый пакет ничего не изменил, а тот, кого он ждал, уже идёт дальше.
            }
        }
        return commitOn(*connection, configuration, user, commit, postponed);
    } catch (const storage::StorageError& error) {
        if (connection->isOpen()) {
            throw;
        }
        throw CommitUnknown(error.what());
    }
}

} // namespace platform::server
