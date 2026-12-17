#include <platform/storage/RecordStorage.hpp>

#include <cstddef>
#include <unordered_map>
#include <utility>
#include <variant>

namespace platform::storage {

namespace {

using kernel::Uuid;
using kernel::Value;

// Колонки и их значения для INSERT и UPDATE.
class ColumnValues {
public:
    explicit ColumnValues(const SqlDialect& dialect) : dialect_(dialect) {}

    void add(const std::string& column, const Value& value) {
        columns_.push_back(column);
        values_.push_back(dialect_.toText(value));
    }
    void add(const std::vector<kernel::FieldValue>& fields) {
        for (const kernel::FieldValue& field : fields) {
            add(field.field, field.value);
        }
    }

    void insertInto(Transaction& transaction, const std::string& table) const {
        transaction.query(dialect_.insertRow(table, columns_), values_);
    }
    void updateIn(Transaction& transaction, const std::string& table, const Uuid& id) const {
        Transaction::Row parameters = values_;
        parameters.push_back(dialect_.toText(id));
        transaction.query(dialect_.updateRow(table, columns_), parameters);
    }

private:
    const SqlDialect& dialect_;
    std::vector<std::string> columns_;
    Transaction::Row values_;
};

// Сначала service, затем имена полей.
std::vector<std::string> withFieldNames(std::vector<std::string> service,
                                        const kernel::FieldSet& fields) {
    for (const kernel::FieldDescriptor& field : fields.all()) {
        service.push_back(field.name);
    }
    return service;
}

// Непустые поля из строки результата. first - номер колонки первого поля.
std::vector<kernel::FieldValue> readFields(const SqlDialect& dialect, const Transaction::Row& row,
                                           const kernel::FieldSet& fields, std::size_t first) {
    std::vector<kernel::FieldValue> values;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const kernel::FieldDescriptor& field = fields.all()[i];
        Value value = dialect.fromText(row.at(first + i), fieldColumn(field).type.kind);
        if (!kernel::isNull(value)) {
            values.push_back({field.name, std::move(value)});
        }
    }
    return values;
}

std::string describeErrors(const std::string& record,
                           const std::vector<kernel::ValidationError>& errors) {
    std::string text = "Запись " + record + " не сохранена";
    const char* separator = ": ";
    for (const kernel::ValidationError& error : errors) {
        text += separator + error.path + " - " + error.message;
        separator = ", ";
    }
    return text;
}

std::vector<Uuid> rowOrder(const kernel::TablePart& part) {
    std::vector<Uuid> order;
    order.reserve(part.size());
    for (const kernel::Row& row : part.rows()) {
        order.push_back(row.id());
    }
    return order;
}

// Номера строк от 1.
std::unordered_map<Uuid, std::int64_t> lineNumbers(const std::vector<Uuid>& order) {
    std::unordered_map<Uuid, std::int64_t> numbers;
    for (const Uuid& id : order) {
        const auto number = static_cast<std::int64_t>(numbers.size()) + 1;
        numbers.emplace(id, number);
    }
    return numbers;
}

} // namespace

ValidationFailed::ValidationFailed(const std::string& record,
                                   std::vector<kernel::ValidationError> errors)
    : StorageError(describeErrors(record, errors)), errors_(std::move(errors)) {}

const std::vector<kernel::ValidationError>& ValidationFailed::errors() const noexcept {
    return errors_;
}

RecordStorage::RecordStorage(Transaction& transaction, const SqlDialect& dialect,
                             const kernel::Schema& schema)
    : transaction_(transaction), dialect_(dialect), schema_(schema) {}

std::optional<kernel::Record> RecordStorage::load(std::string_view record, const Uuid& id) {
    const Descriptor descriptor = schema_.get(record);
    while (true) {
        std::optional<kernel::RecordSnapshot> snapshot = readRecord(*descriptor, id, RowLock::None);
        if (!snapshot) {
            return std::nullopt;
        }
        snapshot->tableParts = readTableParts(*descriptor, id);
        // Запись и её строки читают разные запросы. Если между ними запись сохранил кто-то другой,
        // строки могут быть от новой версии: читаем заново.
        if (descriptor->tableParts.empty() || readVersion(*descriptor, id) == snapshot->version) {
            return kernel::Record::fromSnapshot(descriptor, *snapshot);
        }
    }
}

kernel::Record RecordStorage::save(const kernel::ChangeSet& changes, const Uuid& user) {
    if (user.isNil()) {
        throw StorageError("Не указан пользователь, сохраняющий запись");
    }
    kernel::Record record = lockRecord(schema_.get(changes.record), changes.id);
    std::unordered_map<std::string, std::vector<Uuid>> previousOrders;
    for (const kernel::TablePartDescriptor& part : record.descriptor().tableParts) {
        previousOrders.emplace(part.name, rowOrder(record.tablePart(part.name)));
    }

    record.applyChanges(changes);
    if (!record.isModified()) {
        return record;
    }
    if (!record.changesOnlyDeletionMark()) {
        if (std::vector<kernel::ValidationError> errors = record.validate(); !errors.empty()) {
            throw ValidationFailed(changes.record, std::move(errors));
        }
    }

    // Только то, что действительно отличается от записи в базе.
    const kernel::ChangeSet actual = record.collectChanges();
    const kernel::SaveStamp stamp{record.version() + 1, user, kernel::DateTime::now()};
    if (record.isNew()) {
        insertRecord(actual, stamp);
    } else {
        updateRecord(actual, stamp);
    }
    for (const kernel::TablePartChange& part : actual.tableParts) {
        saveTablePart(actual, part, previousOrders.at(part.part));
    }
    record.acceptChanges(stamp);
    return record;
}

std::optional<kernel::RecordSnapshot>
RecordStorage::readRecord(const kernel::RecordDescriptor& descriptor, const Uuid& id,
                          RowLock lock) {
    const std::vector<std::string> columns = withFieldNames(
        {"version", "deleted", "created_by", "created_at", "updated_by", "updated_at"},
        descriptor.fields);
    const std::vector<Transaction::Row> rows = transaction_.query(
        dialect_.selectRecord(descriptor.name, columns, lock), {dialect_.toText(id)});
    if (rows.empty()) {
        return std::nullopt;
    }

    const Transaction::Row& row = rows.front();
    const auto userAt = [&](std::size_t index) {
        return std::get<Uuid>(dialect_.fromText(row.at(index), ColumnKind::Uuid));
    };
    const auto timeAt = [&](std::size_t index) {
        return std::get<kernel::DateTime>(dialect_.fromText(row.at(index), ColumnKind::DateTime));
    };
    kernel::RecordSnapshot snapshot;
    snapshot.record = descriptor.name;
    snapshot.id = id;
    snapshot.version = std::get<std::int64_t>(dialect_.fromText(row.at(0), ColumnKind::Integer));
    snapshot.deleted = std::get<bool>(dialect_.fromText(row.at(1), ColumnKind::Boolean));
    snapshot.audit = kernel::AuditInfo{userAt(2), timeAt(3), userAt(4), timeAt(5)};
    snapshot.fields = readFields(dialect_, row, descriptor.fields, 6);
    return snapshot;
}

std::vector<kernel::TablePartSnapshot>
RecordStorage::readTableParts(const kernel::RecordDescriptor& descriptor, const Uuid& id) {
    std::vector<kernel::TablePartSnapshot> parts;
    for (const kernel::TablePartDescriptor& part : descriptor.tableParts) {
        kernel::TablePartSnapshot snapshot{part.name};
        const std::string table = kernel::tablePartTableName(descriptor.name, part.name);
        for (const Transaction::Row& row :
             transaction_.query(dialect_.selectPartRows(table, withFieldNames({"id"}, part.fields)),
                                {dialect_.toText(id)})) {
            const Value rowId = dialect_.fromText(row.at(0), ColumnKind::Uuid);
            snapshot.rows.push_back(
                {std::get<Uuid>(rowId), readFields(dialect_, row, part.fields, 1)});
        }
        parts.push_back(std::move(snapshot));
    }
    return parts;
}

std::int64_t RecordStorage::readVersion(const kernel::RecordDescriptor& descriptor,
                                        const Uuid& id) {
    const std::vector<Transaction::Row> rows = transaction_.query(
        dialect_.selectRecord(descriptor.name, {"version"}, RowLock::None), {dialect_.toText(id)});
    if (rows.empty()) {
        return 0;
    }
    return std::get<std::int64_t>(dialect_.fromText(rows.front().at(0), ColumnKind::Integer));
}

// Если записи нет - новая, версии 0: расхождение версий заметит Record::applyChanges.
kernel::Record RecordStorage::lockRecord(const Descriptor& descriptor, const Uuid& id) {
    std::optional<kernel::RecordSnapshot> snapshot =
        readRecord(*descriptor, id, RowLock::ForUpdate);
    if (!snapshot) {
        return kernel::Record::create(descriptor, id);
    }
    snapshot->tableParts = readTableParts(*descriptor, id);
    return kernel::Record::fromSnapshot(descriptor, *snapshot);
}

void RecordStorage::insertRecord(const kernel::ChangeSet& changes, const kernel::SaveStamp& stamp) {
    ColumnValues values(dialect_);
    values.add("id", changes.id);
    values.add("version", stamp.version);
    values.add("deleted", changes.deleted.value_or(false));
    values.add("created_by", stamp.user);
    values.add("created_at", stamp.time);
    values.add("updated_by", stamp.user);
    values.add("updated_at", stamp.time);
    values.add(changes.fields);
    values.insertInto(transaction_, changes.record);
}

void RecordStorage::updateRecord(const kernel::ChangeSet& changes, const kernel::SaveStamp& stamp) {
    ColumnValues values(dialect_);
    values.add("version", stamp.version);
    values.add("updated_by", stamp.user);
    values.add("updated_at", stamp.time);
    if (changes.deleted) {
        values.add("deleted", *changes.deleted);
    }
    values.add(changes.fields);
    values.updateIn(transaction_, changes.record, changes.id);
}

void RecordStorage::saveTablePart(const kernel::ChangeSet& changes,
                                  const kernel::TablePartChange& part,
                                  const std::vector<Uuid>& previousOrder) {
    const std::string table = kernel::tablePartTableName(changes.record, part.part);
    const auto previous = lineNumbers(previousOrder);
    const auto current = lineNumbers(part.order ? *part.order : previousOrder);

    for (const kernel::RowChange& row : part.rows) {
        ColumnValues values(dialect_);
        switch (row.kind) {
        case kernel::RowChangeKind::Removed:
            transaction_.query(dialect_.deleteRow(table), {dialect_.toText(row.rowId)});
            break;
        case kernel::RowChangeKind::Added:
            values.add("id", row.rowId);
            values.add("record_id", changes.id);
            values.add("line_number", current.at(row.rowId));
            values.add(row.fields);
            values.insertInto(transaction_, table);
            break;
        case kernel::RowChangeKind::Modified:
            values.add(row.fields);
            values.updateIn(transaction_, table, row.rowId);
            break;
        }
    }
    // Оставшиеся строки, которые сдвинулись.
    for (const auto& [id, number] : current) {
        const auto before = previous.find(id);
        if (before != previous.end() && before->second != number) {
            ColumnValues values(dialect_);
            values.add("line_number", number);
            values.updateIn(transaction_, table, id);
        }
    }
}

} // namespace platform::storage
