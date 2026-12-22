#pragma once

#include "ConnectionPool.hpp"
#include <platform/kernel/Schema.hpp>
#include <platform/protocol/Protocol.hpp>

#include <vector>

namespace platform::server {

// Записи для Fetch (D-067), результаты в порядке items. Record каждого элемента должен быть в
// schema. Права не проверяются (этап 3.6). Ошибка СУБД - storage::StorageError.
std::vector<protocol::FetchResult> fetchRecords(ConnectionPool& pool, const kernel::Schema& schema,
                                                const std::vector<protocol::FetchItem>& items);

} // namespace platform::server
