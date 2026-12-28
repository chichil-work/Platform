#pragma once

#include "ConnectionPool.hpp"
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace platform::server {

// История записи (D-136) от имени user. Без права читать Record - пустая, как у записи, которой нет
// (D-066). Record - из schema. Ошибка СУБД - storage::StorageError.
protocol::History readHistory(ConnectionPool& pool, const kernel::Schema& schema,
                              const kernel::Uuid& user, const protocol::HistoryQuery& query);
// Запись в прежней версии. nullopt - нет записи, такой версии или права читать Record.
std::optional<kernel::RecordSnapshot>
readVersion(ConnectionPool& pool, const kernel::Schema& schema, const kernel::Uuid& user,
            const std::string& record, const kernel::Uuid& id, std::int64_t version);

} // namespace platform::server
