#pragma once

#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <optional>
#include <string>
#include <vector>

// Отложенные правки пользователей (D-091, D-095). Каждый запрос ограничен автором: чужое отложенное
// не отличить от того, которого нет.
namespace platform::storage {

// Служебная таблица реорганизации, её создаёт reorganize.
inline constexpr const char* kPostponedTable = "platform__postponed";

struct PostponedRow {
    kernel::Uuid id;
    // Имя Record, каким оно было, когда правки отложили.
    std::string record;
    kernel::Uuid recordId;
    kernel::DateTime time;
};

// Без содержимого, от давнего к новому.
PLATFORM_STORAGE_EXPORT std::vector<PostponedRow>
findPostponed(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user);
// Содержимое - текст, его смысл знает сервер. nullopt - такого у пользователя нет.
PLATFORM_STORAGE_EXPORT std::optional<std::string> findPostponedContent(Transaction& transaction,
                                                                        const SqlDialect& dialect,
                                                                        const kernel::Uuid& user,
                                                                        const kernel::Uuid& id);
PLATFORM_STORAGE_EXPORT void addPostponed(Transaction& transaction, const SqlDialect& dialect,
                                          const kernel::Uuid& user, const PostponedRow& row,
                                          const std::string& content);
// Отложенного может и не быть.
PLATFORM_STORAGE_EXPORT void removePostponed(Transaction& transaction, const SqlDialect& dialect,
                                             const kernel::Uuid& user, const kernel::Uuid& id);

} // namespace platform::storage
