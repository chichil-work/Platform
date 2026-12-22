#include "Fetch.hpp"

#include <platform/storage/AccessRights.hpp>
#include <platform/storage/RecordStorage.hpp>

#include <cstdint>
#include <memory>
#include <optional>

namespace platform::server {

std::vector<protocol::FetchResult> fetchRecords(ConnectionPool& pool, const kernel::Schema& schema,
                                                const kernel::Uuid& user,
                                                const std::vector<protocol::FetchItem>& items) {
    std::vector<protocol::FetchResult> results;
    results.reserve(items.size());
    if (items.empty()) {
        return results;
    }
    const ConnectionPool::Lease connection = pool.acquire();
    // Только чтение: транзакция откатывается.
    const std::unique_ptr<storage::Transaction> transaction = connection->begin();
    const storage::AccessRights rights =
        storage::loadAccessRights(*transaction, connection->dialect(), user);
    storage::RecordStorage storage(*transaction, connection->dialect(), schema);
    for (const protocol::FetchItem& item : items) {
        if (!rights.canRead(item.record)) {
            results.push_back({protocol::FetchStatus::Missing});
            continue;
        }
        // Сначала только версия: у клиента часто уже есть нужная.
        const std::int64_t version = storage.version(item.record, item.id);
        if (version == 0) {
            results.push_back({protocol::FetchStatus::Missing});
            continue;
        }
        if (version == item.knownVersion) {
            results.push_back({protocol::FetchStatus::UpToDate});
            continue;
        }
        // Запись могла измениться или исчезнуть после чтения версии.
        const std::optional<kernel::Record> record = storage.load(item.record, item.id);
        if (!record) {
            results.push_back({protocol::FetchStatus::Missing});
        } else if (record->version() == item.knownVersion) {
            results.push_back({protocol::FetchStatus::UpToDate});
        } else {
            results.push_back({protocol::FetchStatus::Changed, record->toSnapshot()});
        }
    }
    return results;
}

} // namespace platform::server
