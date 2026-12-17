#include "PlatformMigrations.hpp"

#include <platform/storage/TableDefinition.hpp>

#include <string>
#include <utility>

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

storage::ColumnDefinition column(std::string name, storage::ColumnKind kind, bool notNull) {
    storage::ColumnDefinition result{std::move(name), {kind}};
    result.notNull = notNull;
    return result;
}

storage::ColumnDefinition indexed(storage::ColumnDefinition definition) {
    definition.indexed = true;
    return definition;
}

storage::ColumnDefinition references(storage::ColumnDefinition definition, std::string table,
                                     bool cascade) {
    definition.reference = storage::ColumnReference{std::move(table), cascade};
    return definition;
}

// Журнал изменений (D-045). Колонки записаны буквально, как и всё в выпущенных шагах.
storage::CreateTables changeJournal() {
    using storage::ColumnKind;
    storage::ColumnDefinition id = column("id", ColumnKind::Uuid, true);
    id.primaryKey = true;
    const storage::TableDefinition changes{
        "platform_change",
        {
            id,
            column("record", ColumnKind::Text, true),
            indexed(column("record_id", ColumnKind::Uuid, true)),
            column("version", ColumnKind::Integer, true),
            indexed(column("commit_id", ColumnKind::Uuid, true)),
            references(column("changed_by", ColumnKind::Uuid, true), "platform_user", false),
            column("changed_at", ColumnKind::DateTime, true),
        }};
    const storage::TableDefinition values{
        "platform_change_value",
        {
            references(indexed(column("change_id", ColumnKind::Uuid, true)), "platform_change",
                       true),
            column("table_name", ColumnKind::Text, true),
            column("row_id", ColumnKind::Uuid, false),
            column("column_name", ColumnKind::Text, true),
            column("old_value", ColumnKind::Text, false),
            column("new_value", ColumnKind::Text, false),
        }};
    return {{changes, values}};
}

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
               ExecuteSql{{{DatabaseEngine::PostgreSql, kInsertBuiltinUsers}}}}},
             {2, "create_change_journal", {changeJournal()}}}};
}

} // namespace platform::server
