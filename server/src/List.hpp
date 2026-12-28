#pragma once

#include "ConnectionPool.hpp"
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/Value.hpp>
#include <platform/protocol/Protocol.hpp>

#include <vector>

namespace platform::server {

// Часть списка записей (D-097) от имени user. Без права читать Record - пустая, как у пустой
// таблицы (D-066). kernel::KernelError - запрос не подходит к описанию Record, StorageError -
// ошибка базы.
kernel::ListPage listRecords(ConnectionPool& pool, const kernel::Schema& schema,
                             const kernel::Uuid& user, const kernel::ListQuery& query);
// Record из schema, которые user вправе читать (D-133). StorageError - ошибка базы.
protocol::Catalog readableRecords(ConnectionPool& pool, const kernel::Schema& schema,
                                  const kernel::Uuid& user);
// Представления записей (D-135) в порядке records, Record каждой - из schema. Права читать эти
// записи не нужны (D-138). Пусто, если у Record его нет или нет записи. StorageError - ошибка базы.
std::vector<kernel::Value> readPresentations(ConnectionPool& pool, const kernel::Schema& schema,
                                             const std::vector<protocol::RecordRef>& records);

} // namespace platform::server
