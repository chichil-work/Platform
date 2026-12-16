#include <platform/kernel/PlatformModule.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/storage/TableDefinition.hpp>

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
        ColumnDefinition column{field.name, columnTypeOf(field.type)};
        if (field.type.kind() == kernel::FieldKind::Reference) {
            column.reference = ColumnReference{field.type.targetRecord()};
            column.indexed = true;
        }
        table.columns.push_back(std::move(column));
    }
}

TableDefinition describeRecord(const kernel::RecordDescriptor& record) {
    TableDefinition table{record.name};
    table.columns = {
        idColumn(),
        serviceColumn("version", ColumnKind::Integer),
        serviceColumn("deleted", ColumnKind::Boolean),
        userColumn("created_by"),
        serviceColumn("created_at", ColumnKind::DateTime),
        userColumn("updated_by"),
        serviceColumn("updated_at", ColumnKind::DateTime),
    };
    appendFields(table, record.fields);
    return table;
}

TableDefinition describeTablePart(const kernel::RecordDescriptor& record,
                                  const kernel::TablePartDescriptor& part) {
    ColumnDefinition owner = serviceColumn("record_id", ColumnKind::Uuid);
    owner.reference = ColumnReference{record.name, true};
    owner.indexed = true;

    TableDefinition table{kernel::tablePartTableName(record.name, part.name)};
    table.columns = {idColumn(), std::move(owner),
                     serviceColumn("line_number", ColumnKind::Integer)};
    appendFields(table, part.fields);
    return table;
}

} // namespace

std::vector<TableDefinition> describeTables(const kernel::Schema& schema) {
    if (!schema.find(kernel::PlatformUser::kRecordName)) {
        throw StorageError("В схеме нет служебного модуля platform");
    }
    std::vector<TableDefinition> tables;
    for (const auto& record : schema.records()) {
        tables.push_back(describeRecord(*record));
        for (const kernel::TablePartDescriptor& part : record->tableParts) {
            tables.push_back(describeTablePart(*record, part));
        }
    }
    return tables;
}

} // namespace platform::storage
