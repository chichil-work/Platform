#include "History.hpp"

#include <platform/kernel/PlatformUser.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/ValueText.hpp>
#include <platform/storage/AccessRights.hpp>
#include <platform/storage/RecordList.hpp>
#include <platform/storage/RecordStorage.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace platform::server {

namespace {

// Имя части из имени её таблицы. Пусто - таблица самого Record. Части может уже не быть в описании.
std::string partOf(const std::string& record, const std::string& table) {
    const std::size_t prefix = kernel::tablePartTableName(record, "").size();
    return table.size() > prefix ? table.substr(prefix) : std::string();
}

// Место поля для сортировки: сначала служебные, потом в порядке описания, последними - те, которых
// в описании больше нет.
std::size_t placeOf(const kernel::FieldSet& fields, const std::string& name) {
    if (kernel::isServiceField(name)) {
        return 0;
    }
    return fields.indexOf(name).value_or(fields.size()) + 1;
}

void sortValues(const kernel::RecordDescriptor& record,
                std::vector<protocol::HistoryValue>& values) {
    const auto place = [&record](const protocol::HistoryValue& value) {
        if (value.part.empty()) {
            return std::tuple(std::size_t{0}, value.rowId, placeOf(record.fields, value.field));
        }
        const auto part = std::find_if(
            record.tableParts.begin(), record.tableParts.end(),
            [&value](const kernel::TablePartDescriptor& own) { return own.name == value.part; });
        const auto index =
            static_cast<std::size_t>(std::distance(record.tableParts.begin(), part)) + 1;
        return std::tuple(index, value.rowId,
                          part == record.tableParts.end() ? std::size_t{0}
                                                          : placeOf(part->fields, value.field));
    };
    std::stable_sort(
        values.begin(), values.end(),
        [&place](const protocol::HistoryValue& left, const protocol::HistoryValue& right) {
            return place(left) < place(right);
        });
}

} // namespace

protocol::History readHistory(ConnectionPool& pool, const kernel::Schema& schema,
                              const kernel::Uuid& user, const protocol::HistoryQuery& query) {
    const ConnectionPool::Lease connection = pool.acquire();
    // Права, журнал и имена авторов - на один момент.
    const std::unique_ptr<storage::Transaction> transaction = connection->beginSnapshot();
    const storage::SqlDialect& dialect = connection->dialect();
    if (!storage::loadAccessRights(*transaction, dialect, user).canRead(query.record)) {
        return {};
    }
    storage::RecordStorage storage(*transaction, dialect, schema);
    std::int64_t last = storage.version(query.record, query.id);
    if (query.before > 0) {
        last = std::min(last, query.before - 1);
    }
    if (last < 1) {
        return {};
    }
    // Версии идут подряд: каждое сохранение прибавляет единицу.
    const std::int64_t first =
        std::max<std::int64_t>(1, last - static_cast<std::int64_t>(query.limit) + 1);
    std::vector<storage::RecordChange> changes =
        storage.history(query.record, query.id, first, last);

    std::set<kernel::Uuid> authors;
    for (const storage::RecordChange& change : changes) {
        authors.insert(change.user);
    }
    // Как у ссылок, право читать пользователей не нужно (D-138).
    const std::map<kernel::Uuid, kernel::Value> names = storage::readPresentations(
        *transaction, dialect, *schema.get(kernel::PlatformUser::kRecordName),
        {authors.begin(), authors.end()});
    const auto descriptor = schema.get(query.record);
    protocol::History history{.more = first > 1};
    for (auto change = changes.rbegin(); change != changes.rend(); ++change) {
        const auto name = names.find(change->user);
        protocol::HistoryItem item{
            change->version, change->user,
            name == names.end() ? std::string() : kernel::valueText(name->second).value_or(""),
            change->time};
        for (storage::ValueChange& value : change->values) {
            item.values.push_back({partOf(query.record, value.table), value.rowId,
                                   std::move(value.column), std::move(value.oldValue),
                                   std::move(value.newValue)});
        }
        sortValues(*descriptor, item.values);
        history.items.push_back(std::move(item));
    }
    return history;
}

std::optional<kernel::RecordSnapshot>
readVersion(ConnectionPool& pool, const kernel::Schema& schema, const kernel::Uuid& user,
            const std::string& record, const kernel::Uuid& id, std::int64_t version) {
    const ConnectionPool::Lease connection = pool.acquire();
    const std::unique_ptr<storage::Transaction> transaction = connection->beginSnapshot();
    if (!storage::loadAccessRights(*transaction, connection->dialect(), user).canRead(record)) {
        return std::nullopt;
    }
    const std::optional<kernel::Record> found =
        storage::RecordStorage(*transaction, connection->dialect(), schema)
            .loadVersion(record, id, version);
    return found ? std::optional(found->toSnapshot()) : std::nullopt;
}

} // namespace platform::server
