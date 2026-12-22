#pragma once

#include "ConnectionPool.hpp"
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <vector>

namespace platform::server {

// Записи для Fetch (D-067) от имени user, результаты в порядке items. Record каждого элемента
// должен быть в schema. Запись Record, который user не вправе читать, - Missing, как запись,
// которой нет (D-066). Ошибка СУБД - storage::StorageError.
std::vector<protocol::FetchResult> fetchRecords(ConnectionPool& pool, const kernel::Schema& schema,
                                                const kernel::Uuid& user,
                                                const std::vector<protocol::FetchItem>& items);

} // namespace platform::server
