#include <platform/kernel/PlatformModule.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <cstddef>
#include <string>
#include <utility>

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

void appendFields(TableDefinition& table, const kernel::FieldSet& fields) {
    for (const kernel::FieldDescriptor& field : fields.all()) {
        table.columns.push_back(fieldColumn(field));
    }
}

} // namespace

ColumnDefinition fieldColumn(const kernel::FieldDescriptor& field) {
    ColumnDefinition column{field.name, columnTypeOf(field.type)};
    if (field.type.kind() == kernel::FieldKind::Reference) {
        column.reference = ColumnReference{field.type.targetRecord()};
        column.indexed = true;
    }
    return column;
}

TableDefinition recordTable(const std::string& record, const kernel::FieldSet& fields) {
    TableDefinition table{record};
    table.kind = TableKind::Record;
    appendFields(table, fields);
    return table;
}

TableDefinition tablePartTable(const std::string& record, const std::string& part,
                               const kernel::FieldSet& fields) {
    TableDefinition table{kernel::tablePartTableName(record, part)};
    table.kind = TableKind::TablePart;
    appendFields(table, fields);
    return table;
}

TableDefinition withServiceColumns(const TableDefinition& table) {
    std::vector<ColumnDefinition> columns;
    switch (table.kind) {
    case TableKind::Plain:
        return table;
    case TableKind::Record:
        columns = {
            idColumn(),
            serviceColumn("version", ColumnKind::Integer),
            serviceColumn("deleted", ColumnKind::Boolean),
            userColumn("created_by"),
            serviceColumn("created_at", ColumnKind::DateTime),
            userColumn("updated_by"),
            serviceColumn("updated_at", ColumnKind::DateTime),
        };
        break;
    case TableKind::TablePart: {
        const std::size_t separator = table.name.find("__");
        if (separator == std::string::npos) {
            throw StorageError("Табличная часть \"" + table.name + "\" без имени Record");
        }
        ColumnDefinition owner = serviceColumn("record_id", ColumnKind::Uuid);
        owner.reference = ColumnReference{table.name.substr(0, separator), true};
        owner.indexed = true;
        columns = {idColumn(), std::move(owner), serviceColumn("line_number", ColumnKind::Integer)};
        break;
    }
    }
    columns.insert(columns.end(), table.columns.begin(), table.columns.end());
    return {table.name, std::move(columns)};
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
        tables.push_back(withServiceColumns(recordTable(record->name, record->fields)));
        for (const kernel::TablePartDescriptor& part : record->tableParts) {
            tables.push_back(
                withServiceColumns(tablePartTable(record->name, part.name, part.fields)));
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
