#pragma once

#include "ConnectionPool.hpp"
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/storage/AccessRights.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// Отложенные правки (D-091, D-095). user - всегда тот, кто вошёл: чужое отложенное не отличить от
// того, которого нет, и администратору базы тоже.
namespace platform::server {

// Отложить нельзя. Текст - для пользователя.
class PostponeRefused : public std::runtime_error {
public:
    PostponeRefused(protocol::ErrorCode code, const std::string& message)
        : std::runtime_error(message), code_(code) {}

    protocol::ErrorCode code() const noexcept { return code_; }

private:
    protocol::ErrorCode code_;
};

// Откладывает правки под номером id. Record правок должен быть в schema. У записи бывает только
// одно отложенное: если оно уже есть, новое заменяет его, только когда replaces - его номер, иначе
// всё остаётся как было. Повтор с тем же id отдаёт прежний ответ.
// PostponeRefused - нет права читать Record или отложенного уже слишком много. StorageError.
protocol::PostponeResult postpone(ConnectionPool& pool, const kernel::Schema& schema,
                                  const kernel::Uuid& user, const kernel::Uuid& id,
                                  const protocol::Draft& draft,
                                  const std::optional<kernel::Uuid>& replaces);

// Правки в том виде, в каком их отложили: имена полей могли с тех пор измениться. nullopt - такого
// у пользователя нет или он больше не вправе читать Record. StorageError; std::runtime_error, если
// содержимое повреждено.
std::optional<protocol::Draft> readPostponed(ConnectionPool& pool, const kernel::Schema& schema,
                                             const kernel::Uuid& user, const kernel::Uuid& id);

// Всё, что пользователь вправе прочитать, от давнего к новому, под нынешними именами Record.
std::vector<protocol::Postponed> listPostponed(storage::Transaction& transaction,
                                               const storage::SqlDialect& dialect,
                                               const kernel::Schema& schema,
                                               const storage::AccessRights& rights,
                                               const kernel::Uuid& user);

} // namespace platform::server
