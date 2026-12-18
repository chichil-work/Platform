#include "PlatformUpdates.hpp"

#include <platform/kernel/PlatformModule.hpp>

#include <string>

namespace platform::server {

namespace {

// Автор всех встроенных пользователей, включая себя, - Система: её id оканчивается на 3.
// Обработчик работает с таблицей в нынешнем виде и меняется вместе с ней.
constexpr const char* kInsertBuiltinUsers = R"(
INSERT INTO platform_user
    (id, version, deleted, created_by, created_at, updated_by, updated_at, name)
SELECT builtin.id::uuid, 1, false, author.id, now(), author.id, now(), builtin.name
FROM (VALUES
    ('00000000-0000-8000-8000-000000000001', 'Администратор'),
    ('00000000-0000-8000-8000-000000000002', 'Пользователь'),
    ('00000000-0000-8000-8000-000000000003', 'Система')
) AS builtin (id, name)
CROSS JOIN (SELECT '00000000-0000-8000-8000-000000000003'::uuid AS id) AS author
ON CONFLICT (id) DO NOTHING
)";

} // namespace

storage::ModuleUpdates platformUpdates() {
    return {std::string(kernel::kPlatformModuleName),
            1,
            {storage::sqlHandler(1, "create_builtin_users",
                                 {{storage::DatabaseEngine::PostgreSql, kInsertBuiltinUsers}})}};
}

const kernel::Module& PlatformServerModule::shared() const {
    static const kernel::PlatformModule instance{};
    return instance;
}

storage::ModuleUpdates PlatformServerModule::updates() const {
    return platformUpdates();
}

} // namespace platform::server
