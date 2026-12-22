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

// Логины встроенных пользователей (D-065). Логин, который уже задан, не меняется.
constexpr const char* kSetBuiltinLogins = R"(
UPDATE platform_user SET login = builtin.login
FROM (VALUES
    ('00000000-0000-8000-8000-000000000001', 'admin'),
    ('00000000-0000-8000-8000-000000000002', 'user'),
    ('00000000-0000-8000-8000-000000000003', 'system')
) AS builtin (id, login)
WHERE platform_user.id = builtin.id::uuid AND platform_user.login IS NULL
)";

// Встроенная роль «Администратор информационной базы» (D-066) от имени Системы.
constexpr const char* kInsertAdministratorRole = R"(
INSERT INTO platform_role
    (id, version, deleted, created_by, created_at, updated_by, updated_at, name)
VALUES ('00000000-0000-8000-8000-000000000101', 1, false,
        '00000000-0000-8000-8000-000000000003', now(),
        '00000000-0000-8000-8000-000000000003', now(), 'Администратор информационной базы')
ON CONFLICT (id) DO NOTHING
)";

// Строка роли у встроенного администратора. Если строка добавлена, запись администратора
// изменилась: её версия растёт, автор изменения - Система.
constexpr const char* kGrantAdministratorRole = R"(
WITH added AS (
    INSERT INTO platform_user__roles (id, record_id, line_number, role)
    VALUES ('00000000-0000-8000-8000-000000000201', '00000000-0000-8000-8000-000000000001', 1,
            '00000000-0000-8000-8000-000000000101')
    ON CONFLICT (id) DO NOTHING
    RETURNING record_id
)
UPDATE platform_user
SET version = version + 1, updated_by = '00000000-0000-8000-8000-000000000003', updated_at = now()
WHERE id IN (SELECT record_id FROM added)
)";

} // namespace

storage::ModuleUpdates platformUpdates() {
    return {.module = std::string(kernel::kPlatformModuleName),
            .version = 3,
            .handlers = {storage::sqlHandler(1, "create_builtin_users",
                                             {{.engine = storage::DatabaseEngine::PostgreSql,
                                               .sql = kInsertBuiltinUsers}}),
                         storage::sqlHandler(2, "set_builtin_logins",
                                             {{.engine = storage::DatabaseEngine::PostgreSql,
                                               .sql = kSetBuiltinLogins}}),
                         storage::sqlHandler(3, "create_administrator_role",
                                             {{.engine = storage::DatabaseEngine::PostgreSql,
                                               .sql = kInsertAdministratorRole}}),
                         storage::sqlHandler(3, "grant_administrator_role",
                                             {{.engine = storage::DatabaseEngine::PostgreSql,
                                               .sql = kGrantAdministratorRole}})}};
}

const kernel::Module& PlatformServerModule::shared() const {
    static const kernel::PlatformModule instance{};
    return instance;
}

storage::ModuleUpdates PlatformServerModule::updates() const {
    return platformUpdates();
}

} // namespace platform::server
