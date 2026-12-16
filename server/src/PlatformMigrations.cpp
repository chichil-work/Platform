#include "PlatformMigrations.hpp"

#include <platform/storage/TableDefinition.hpp>

namespace platform::server {

namespace {

// Автор всех встроенных пользователей, включая себя, - Система: её id оканчивается на 3.
// Значения записаны буквально, потому что выпущенный шаг не меняется.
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
)";

} // namespace

storage::ModuleMigrations platformMigrations() {
    using kernel::FieldSet;
    using kernel::FieldType;
    using namespace storage;

    return {"platform",
            {{1,
              "create_users",
              {CreateTables{
                   {recordTable("platform_user", FieldSet({{"name", FieldType::string(100)}}))}},
               ExecuteSql{{{DatabaseEngine::PostgreSql, kInsertBuiltinUsers}}}}}}};
}

} // namespace platform::server
