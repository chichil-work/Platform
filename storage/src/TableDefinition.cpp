#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <string>
#include <utility>
#include <vector>

namespace platform::storage {

namespace {

ColumnType columnTypeOf(const kernel::FieldType& type) {
    switch (type.kind()) {
    case kernel::FieldKind::Boolean:
        return {ColumnKind::Boolean};
    case kernel::FieldKind::Integer:
        return {ColumnKind::Integer};
    case kernel::FieldKind::Decimal:
        return {ColumnKind::Decimal, type.precision(), type.scale()};
    case kernel::FieldKind::String:
        return {ColumnKind::String, 0, 0, type.maxLength()};
    case kernel::FieldKind::Text:
        return {ColumnKind::Text};
    case kernel::FieldKind::Date:
        return {ColumnKind::Date};
    case kernel::FieldKind::DateTime:
        return {ColumnKind::DateTime};
    case kernel::FieldKind::Reference:
        return {ColumnKind::Uuid};
    }
    throw StorageError("Неизвестный тип поля");
}

ColumnDefinition serviceColumn(std::string name, ColumnKind kind) {
    ColumnDefinition column{std::move(name), {kind}};
    column.notNull = true;
    return column;
}

ColumnDefinition idColumn() {
    ColumnDefinition column = serviceColumn("id", ColumnKind::Uuid);
    column.primaryKey = true;
    return column;
}

// Без индекса: поиск записей по автору редкий, а индекс рос бы в каждой таблице.
ColumnDefinition userColumn(std::string name) {
    ColumnDefinition column = serviceColumn(std::move(name), ColumnKind::Uuid);
    column.reference = ColumnReference{std::string(kernel::PlatformUser::kRecordName)};
    return column;
}

// Сначала служебные колонки, затем поля модуля.
TableDefinition withFields(std::string name, std::vector<ColumnDefinition> columns,
                           const kernel::FieldSet& fields) {
    for (const kernel::FieldDescriptor& field : fields.all()) {
        columns.push_back(fieldColumn(field));
    }
    return {std::move(name), std::move(columns)};
}

TableDefinition recordTable(const kernel::RecordDescriptor& record) {
    // Список по умолчанию начинается с созданных последними (D-102).
    ColumnDefinition createdAt = serviceColumn(kernel::kCreatedAt, ColumnKind::DateTime);
    createdAt.sorted = true;
    return withFields(record.name,
                      {
                          idColumn(),
                          serviceColumn("version", ColumnKind::Integer),
                          serviceColumn("deleted", ColumnKind::Boolean),
                          userColumn("created_by"),
                          std::move(createdAt),
                          userColumn("updated_by"),
                          serviceColumn("updated_at", ColumnKind::DateTime),
                      },
                      record.fields);
}

TableDefinition tablePartTable(const kernel::RecordDescriptor& record,
                               const kernel::TablePartDescriptor& part) {
    ColumnDefinition owner = serviceColumn("record_id", ColumnKind::Uuid);
    owner.reference = ColumnReference{record.name, true};
    owner.indexed = true;
    return withFields(
        kernel::tablePartTableName(record.name, part.name),
        {idColumn(), std::move(owner), serviceColumn("line_number", ColumnKind::Integer)},
        part.fields);
}

} // namespace

ColumnDefinition fieldColumn(const kernel::FieldDescriptor& field) {
    ColumnDefinition column{field.name, columnTypeOf(field.type)};
    if (field.type.kind() == kernel::FieldKind::Reference) {
        column.reference = ColumnReference{field.type.targetRecord()};
        column.indexed = true;
    }
    column.sorted = field.sortable;
    return column;
}

std::vector<TableDefinition> changeJournalTables() {
    const auto column = [](std::string name, ColumnKind kind, bool notNull) {
        ColumnDefinition result{std::move(name), {kind}};
        result.notNull = notNull;
        return result;
    };
    ColumnDefinition recordId = column("record_id", ColumnKind::Uuid, true);
    recordId.indexed = true;
    ColumnDefinition commitId = column("commit_id", ColumnKind::Uuid, true);
    commitId.indexed = true;
    TableDefinition changes{kChangeTable,
                            {idColumn(), column("record", ColumnKind::Text, true), recordId,
                             column("version", ColumnKind::Integer, true), commitId,
                             userColumn("changed_by"),
                             column("changed_at", ColumnKind::DateTime, true)}};

    ColumnDefinition changeId = column("change_id", ColumnKind::Uuid, true);
    changeId.indexed = true;
    changeId.reference = ColumnReference{kChangeTable, true};
    TableDefinition values{kChangeValueTable,
                           {changeId, column("table_name", ColumnKind::Text, true),
                            column("row_id", ColumnKind::Uuid, false),
                            column("column_name", ColumnKind::Text, true),
                            column("old_value", ColumnKind::Text, false),
                            column("new_value", ColumnKind::Text, false)}};
    return {std::move(changes), std::move(values)};
}

std::vector<TableDefinition> describeTables(const kernel::Schema& schema) {
    const bool hasPlatform = schema.find(kernel::PlatformUser::kRecordName) != nullptr;
    if (!schema.records().empty() && !hasPlatform) {
        throw StorageError("В схеме нет служебного модуля platform");
    }
    std::vector<TableDefinition> tables;
    for (const auto& record : schema.records()) {
        tables.push_back(recordTable(*record));
        for (const kernel::TablePartDescriptor& part : record->tableParts) {
            tables.push_back(tablePartTable(*record, part));
        }
    }
    if (hasPlatform) {
        for (TableDefinition& table : changeJournalTables()) {
            tables.push_back(std::move(table));
        }
    }
    return tables;
}

bool isServiceTable(std::string_view table) noexcept {
    return table.starts_with("platform__");
}

} // namespace platform::storage
