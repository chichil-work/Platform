#include "List.hpp"

#include <platform/storage/AccessRights.hpp>
#include <platform/storage/RecordList.hpp>

#include <map>
#include <memory>
#include <set>
#include <string>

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

protocol::Catalog readableRecords(ConnectionPool& pool, const kernel::Schema& schema,
                                  const kernel::Uuid& user) {
    const ConnectionPool::Lease connection = pool.acquire();
    const std::unique_ptr<storage::Transaction> transaction = connection->beginSnapshot();
    const storage::AccessRights rights =
        storage::loadAccessRights(*transaction, connection->dialect(), user);
    protocol::Catalog catalog{.all = rights.isAdministrator()};
    if (!catalog.all) {
        for (const auto& record : schema.records()) {
            if (rights.canRead(record->name)) {
                catalog.records.push_back({record->name, rights.canChange(record->name),
                                           rights.canMarkDeleted(record->name)});
            }
        }
    }
    return catalog;
}

std::vector<kernel::Value> readPresentations(ConnectionPool& pool, const kernel::Schema& schema,
                                             const std::vector<protocol::RecordRef>& records) {
    const ConnectionPool::Lease connection = pool.acquire();
    const std::unique_ptr<storage::Transaction> transaction = connection->beginSnapshot();
    std::map<std::string, std::set<kernel::Uuid>> wanted;
    for (const protocol::RecordRef& item : records) {
        wanted[item.record].insert(item.id);
    }
    std::map<std::string, std::map<kernel::Uuid, kernel::Value>> found;
    for (const auto& [record, ids] : wanted) {
        found[record] = storage::readPresentations(*transaction, connection->dialect(),
                                                   *schema.get(record), {ids.begin(), ids.end()});
    }
    std::vector<kernel::Value> presentations;
    presentations.reserve(records.size());
    for (const protocol::RecordRef& item : records) {
        const auto& ofRecord = found[item.record];
        const auto presentation = ofRecord.find(item.id);
        presentations.push_back(presentation == ofRecord.end() ? kernel::Value{}
                                                               : presentation->second);
    }
    return presentations;
}

} // namespace platform::server
