#include "List.hpp"

#include <platform/storage/AccessRights.hpp>
#include <platform/storage/RecordList.hpp>

#include <memory>

namespace platform::server {

kernel::ListPage listRecords(ConnectionPool& pool, const kernel::Schema& schema,
                             const kernel::Uuid& user, const kernel::ListQuery& query) {
    const ConnectionPool::Lease connection = pool.acquire();
    // Права и обе половины списка - на один момент.
    const std::unique_ptr<storage::Transaction> transaction = connection->beginSnapshot();
    const storage::AccessRights rights =
        storage::loadAccessRights(*transaction, connection->dialect(), user);
    return storage::readList(*transaction, connection->dialect(), schema, rights, query);
}

} // namespace platform::server
