#include "Postponed.hpp"

#include "Base64.hpp"
#include <platform/kernel/DateTime.hpp>
#include <platform/protocol/RecordMessages.hpp>
#include <platform/storage/Postponed.hpp>

#include <algorithm>
#include <memory>
#include <utility>

namespace platform::server {

namespace {

// Номера полей в records.proto не меняются, поэтому содержимое прочитает и следующая сборка.
std::string packDraft(const protocol::Draft& draft) {
    protocol::v1::Draft message;
    protocol::toMessage(draft, message);
    std::vector<unsigned char> bytes(message.ByteSizeLong());
    if (!message.SerializeToArray(bytes.data(), static_cast<int>(bytes.size()))) {
        throw std::runtime_error("не удалось записать отложенные правки");
    }
    return toBase64(bytes);
}

protocol::Draft unpackDraft(const std::string& content) {
    const std::optional<std::vector<unsigned char>> bytes = fromBase64(content);
    protocol::v1::Draft message;
    if (!bytes || !message.ParseFromArray(bytes->data(), static_cast<int>(bytes->size()))) {
        throw std::runtime_error("отложенные правки повреждены");
    }
    return protocol::fromMessage(message);
}

} // namespace

protocol::PostponeResult postpone(ConnectionPool& pool, const kernel::Schema& schema,
                                  const kernel::Uuid& user, const kernel::Uuid& id,
                                  const protocol::Draft& draft,
                                  const std::optional<kernel::Uuid>& replaces) {
    const ConnectionPool::Lease connection = pool.acquire();
    const std::unique_ptr<storage::Transaction> transaction = connection->begin();
    const storage::SqlDialect& dialect = connection->dialect();
    // Устройства откладывают по очереди: иначе у записи стало бы два отложенных.
    transaction->lockKey("postponed " + user.toString());
    const kernel::ChangeSet& changes = draft.changes;
    const storage::AccessRights rights = storage::loadAccessRights(*transaction, dialect, user);
    if (!rights.canRead(changes.record)) {
        throw PostponeRefused(protocol::ErrorCode::AccessDenied,
                              "Нет права читать записи " + changes.record);
    }

    const std::vector<protocol::Postponed> listed =
        listPostponed(*transaction, dialect, schema, rights, user);
    const auto same =
        std::find_if(listed.begin(), listed.end(), [&changes](const protocol::Postponed& item) {
            return item.record == changes.record && item.recordId == changes.id;
        });
    if (same != listed.end()) {
        if (same->id == id) {
            return {true, *same};
        }
        if (same->id != replaces) {
            return {false, *same};
        }
        storage::removePostponed(*transaction, dialect, user, same->id);
    } else if (storage::findPostponed(*transaction, dialect, user).size() >=
               protocol::kMaxPostponed) {
        // Считается и то, что пользователь сейчас не вправе читать.
        throw PostponeRefused(protocol::ErrorCode::LimitReached,
                              "Отложено уже " + std::to_string(protocol::kMaxPostponed) +
                                  " записей, больше нельзя: удалите ненужные");
    }
    const kernel::DateTime now = kernel::DateTime::now();
    storage::addPostponed(*transaction, dialect, user, {id, changes.record, changes.id, now},
                          packDraft(draft));
    transaction->commit();
    return {true, {id, changes.record, changes.id, now}};
}

std::optional<protocol::Draft> readPostponed(ConnectionPool& pool, const kernel::Schema& schema,
                                             const kernel::Uuid& user, const kernel::Uuid& id) {
    const ConnectionPool::Lease connection = pool.acquire();
    // Только чтение: транзакция откатывается.
    const std::unique_ptr<storage::Transaction> transaction = connection->begin();
    const storage::SqlDialect& dialect = connection->dialect();
    const std::vector<protocol::Postponed> listed =
        listPostponed(*transaction, dialect, schema,
                      storage::loadAccessRights(*transaction, dialect, user), user);
    const bool readable =
        std::any_of(listed.begin(), listed.end(),
                    [&id](const protocol::Postponed& item) { return item.id == id; });
    if (!readable) {
        return std::nullopt;
    }
    const std::optional<std::string> content =
        storage::findPostponedContent(*transaction, dialect, user, id);
    // Могло исчезнуть после чтения списка.
    return content ? std::optional(unpackDraft(*content)) : std::nullopt;
}

std::vector<protocol::Postponed> listPostponed(storage::Transaction& transaction,
                                               const storage::SqlDialect& dialect,
                                               const kernel::Schema& schema,
                                               const storage::AccessRights& rights,
                                               const kernel::Uuid& user) {
    std::vector<protocol::Postponed> listed;
    for (const storage::PostponedRow& row : storage::findPostponed(transaction, dialect, user)) {
        const auto record = schema.findRenamed(row.record);
        if (record && rights.canRead(record->name)) {
            listed.push_back({row.id, record->name, row.recordId, row.time});
        }
    }
    return listed;
}

} // namespace platform::server
