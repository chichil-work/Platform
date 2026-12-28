#include "ValueText.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/ValueText.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/ServerModule.hpp>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <map>
#include <numeric>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>

namespace platform::storage {

namespace {

using kernel::Uuid;
using kernel::Value;

constexpr const char* kDeletedColumn = "deleted";
constexpr const char* kLineNumberColumn = "line_number";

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

// Номера строк в новом порядке (D-048): строка сохраняет прежний номер, если он больше номера
// предыдущей, иначе получает следующий. Удаление первой строки не меняет номера остальных.
std::unordered_map<Uuid, std::int64_t>
assignLineNumbers(const std::vector<Uuid>& order,
                  const std::unordered_map<Uuid, std::int64_t>& previous) {
    std::unordered_map<Uuid, std::int64_t> numbers;
    std::int64_t last = 0;
    for (const Uuid& id : order) {
        const auto before = previous.find(id);
        last = before != previous.end() && before->second > last ? before->second : last + 1;
        numbers.emplace(id, last);
    }
    return numbers;
}

Value textValue(const std::optional<std::string>& text) {
    return text ? Value(*text) : Value();
}

// Пустое значение удаляет поле из набора.
void setValue(std::unordered_map<std::string, Value>& values, const std::string& name,
              Value value) {
    if (kernel::isNull(value)) {
        values.erase(name);
    } else {
        values[name] = std::move(value);
    }
}

std::vector<kernel::FieldValue> filledFields(const kernel::FieldSet& fields,
                                             const std::unordered_map<std::string, Value>& values) {
    std::vector<kernel::FieldValue> result;
    for (const kernel::FieldDescriptor& field : fields.all()) {
        const auto found = values.find(field.name);
        if (found != values.end()) {
            result.push_back({field.name, found->second});
        }
    }
    return result;
}

// Строка табличной части, пока отменяются изменения. Без номера - строки в этой версии нет.
struct RowState {
    std::optional<std::int64_t> line;
    std::unordered_map<std::string, Value> fields;
};

// Состояние записи, к которому по одному применяются отмены изменений из журнала.
class VersionBuilder {
public:
    VersionBuilder(
        const kernel::RecordDescriptor& descriptor, const kernel::RecordSnapshot& current,
        const std::unordered_map<std::string, std::unordered_map<Uuid, std::int64_t>>& lines)
        : descriptor_(descriptor), deleted_(current.deleted), parts_(descriptor.tableParts.size()) {
        for (const kernel::FieldValue& field : current.fields) {
            fields_.emplace(field.field, field.value);
        }
        for (const kernel::TablePartSnapshot& part : current.tableParts) {
            const std::size_t index = partIndex(part.part);
            const auto& numbers = lines.at(part.part);
            for (const kernel::RowSnapshot& row : part.rows) {
                RowState& state = parts_[index][row.id];
                state.line = numbers.at(row.id);
                for (const kernel::FieldValue& field : row.fields) {
                    state.fields.emplace(field.field, field.value);
                }
            }
        }
    }

    void undo(const ValueChange& change) {
        if (change.table == descriptor_.name) {
            if (change.column == kDeletedColumn) {
                deleted_ = change.oldValue == "true";
            } else if (const auto* field = descriptor_.fields.find(change.column)) {
                setValue(fields_, change.column,
                         detail::parseValueText(change.oldValue, field->type));
            }
            return;
        }
        for (std::size_t i = 0; i < descriptor_.tableParts.size(); ++i) {
            const kernel::TablePartDescriptor& part = descriptor_.tableParts[i];
            if (!change.rowId ||
                kernel::tablePartTableName(descriptor_.name, part.name) != change.table) {
                continue;
            }
            RowState& row = parts_[i][*change.rowId];
            if (change.column == kLineNumberColumn) {
                const Value line =
                    detail::parseValueText(change.oldValue, kernel::FieldType::integer());
                row.line = kernel::isNull(line) ? std::nullopt
                                                : std::optional(std::get<std::int64_t>(line));
            } else if (const auto* field = part.fields.find(change.column)) {
                setValue(row.fields, change.column,
                         detail::parseValueText(change.oldValue, field->type));
            }
        }
        // Поля и части, которых больше нет, пропускаются: восстановление приблизительное.
    }

    void fill(kernel::RecordSnapshot& snapshot) const {
        snapshot.deleted = deleted_;
        snapshot.fields = filledFields(descriptor_.fields, fields_);
        snapshot.tableParts.clear();
        for (std::size_t i = 0; i < parts_.size(); ++i) {
            std::vector<std::pair<std::int64_t, Uuid>> order;
            for (const auto& [id, row] : parts_[i]) {
                if (row.line) {
                    order.emplace_back(*row.line, id);
                }
            }
            if (order.empty()) {
                continue;
            }
            std::sort(order.begin(), order.end());
            const kernel::TablePartDescriptor& part = descriptor_.tableParts[i];
            kernel::TablePartSnapshot rows{part.name};
            for (const auto& [line, id] : order) {
                rows.rows.push_back({id, filledFields(part.fields, parts_[i].at(id).fields)});
            }
            snapshot.tableParts.push_back(std::move(rows));
        }
    }

private:
    std::size_t partIndex(const std::string& name) const {
        for (std::size_t i = 0; i < descriptor_.tableParts.size(); ++i) {
            if (descriptor_.tableParts[i].name == name) {
                return i;
            }
        }
        throw StorageError("Нет табличной части " + name);
    }

    const kernel::RecordDescriptor& descriptor_;
    bool deleted_;
    std::unordered_map<std::string, Value> fields_;
    std::vector<std::unordered_map<Uuid, RowState>> parts_;
};

// Время, которое обработчик ждал базу: оно не считается работой самого обработчика.
class DatabaseTime {
public:
    using Clock = std::chrono::steady_clock;

    template <typename Action> auto measure(Action action) {
        // И после исключения.
        struct Stop {
            Clock::duration& total;
            const Clock::time_point started = Clock::now();
            ~Stop() { total += Clock::now() - started; }
        };
        const Stop stop{total_};
        return action();
    }
    Clock::duration total() const noexcept { return total_; }

private:
    Clock::duration total_{};
};

// Вызывает обработчик модуля и отказывает, если отказал он. event - для сообщения об ошибке.
template <typename Handler>
void callHandler(const ServerModule& module, const std::string& event, const kernel::Record& record,
                 const DatabaseTime& database, std::chrono::milliseconds limit, Handler handler) {
    const auto broken = [&](const std::string& reason) {
        return kernel::ModuleError(module.shared().descriptor().name,
                                   event + " " + record.descriptor().name + " " +
                                       record.id().toString() + ": " + reason);
    };
    const auto started = DatabaseTime::Clock::now();
    const auto waited = database.total();
    const auto tooLong = [&] {
        return DatabaseTime::Clock::now() - started - (database.total() - waited) >= limit;
    };
    const std::string timeout =
        "обработчик работал дольше " + std::to_string(limit.count()) + " мс, пакет отменён";
    std::vector<kernel::ValidationError> errors;
    try {
        errors = handler();
    } catch (const StorageError& error) {
        // Ошибка СУБД, а не модуля. Но если он работал слишком долго, отключила его она.
        if (tooLong()) {
            throw broken(timeout);
        }
        throw;
    } catch (const std::exception& error) {
        throw broken(error.what());
    } catch (...) {
        throw broken("неизвестное исключение");
    }
    if (tooLong()) {
        throw broken(timeout);
    }
    if (!errors.empty()) {
        throw ValidationFailed(record.descriptor().name, record.id(), std::move(errors));
    }
}

} // namespace

ValidationFailed::ValidationFailed(const std::string& record, const Uuid& id,
                                   std::vector<kernel::ValidationError> errors)
    : StorageError(describeErrors(record, errors)), record_(record), id_(id),
      errors_(std::move(errors)) {}

const std::string& ValidationFailed::record() const noexcept {
    return record_;
}

const Uuid& ValidationFailed::id() const noexcept {
    return id_;
}

const std::vector<kernel::ValidationError>& ValidationFailed::errors() const noexcept {
    return errors_;
}

RecordConflict::RecordConflict(std::string record, const Uuid& id, std::int64_t expected,
                               std::int64_t actual)
    : kernel::VersionConflict(expected, actual), record_(std::move(record)), id_(id) {}

const std::string& RecordConflict::record() const noexcept {
    return record_;
}

const Uuid& RecordConflict::id() const noexcept {
    return id_;
}

// Записи для beforeSave: пакета ещё нет в базе.
class RecordStorage::PendingReader final : public RecordReader {
public:
    PendingReader(RecordStorage& storage, const std::vector<Pending>& items, DatabaseTime& time)
        : storage_(storage), items_(items), time_(time) {}

    std::optional<kernel::Record> load(std::string_view record, const Uuid& id) override {
        const auto item = std::find_if(items_.begin(), items_.end(), [&](const Pending& pending) {
            return pending.record.id() == id && pending.record.descriptor().name == record;
        });
        if (item != items_.end()) {
            return item->record;
        }
        return time_.measure([&] { return storage_.load(record, id); });
    }

private:
    RecordStorage& storage_;
    const std::vector<Pending>& items_;
    DatabaseTime& time_;
};

// Записи для afterSave: пакет уже в базе, эта транзакция его видит.
class RecordStorage::SavedFinder final : public RecordFinder {
public:
    SavedFinder(RecordStorage& storage, DatabaseTime& time) : storage_(storage), time_(time) {}

    std::optional<kernel::Record> load(std::string_view record, const Uuid& id) override {
        return time_.measure([&] { return storage_.load(record, id); });
    }

    std::vector<Uuid> findByText(std::string_view record, std::string_view field,
                                 const std::string& text) override {
        const Descriptor descriptor = storage_.schema_.get(record);
        const kernel::FieldDescriptor* found = descriptor->fields.find(field);
        if (found == nullptr || (found->type.kind() != kernel::FieldKind::String &&
                                 found->type.kind() != kernel::FieldKind::Text)) {
            throw kernel::KernelError("Нет строкового поля " + std::string(field) + " в " +
                                      descriptor->name);
        }
        return time_.measure([&] {
            // Без блокировки не увидеть такое же значение, которое сейчас сохраняет другой (D-084).
            // Два пакета могут взять такие блокировки в разном порядке. Тогда СУБД отменит один
            // из них исключением Deadlock, и сервер его повторит.
            storage_.transaction_.lockKey(descriptor->name + "." + found->name);
            std::vector<Uuid> ids;
            for (const Transaction::Row& row : storage_.transaction_.query(
                     storage_.dialect_.selectByText(descriptor->name, found->name), {text})) {
                ids.push_back(
                    std::get<Uuid>(storage_.dialect_.fromText(row.at(0), ColumnKind::Uuid)));
            }
            return ids;
        });
    }

private:
    RecordStorage& storage_;
    DatabaseTime& time_;
};

RecordStorage::RecordStorage(Transaction& transaction, const SqlDialect& dialect,
                             const kernel::Schema& schema)
    : transaction_(transaction), dialect_(dialect), schema_(schema) {}

std::optional<kernel::Record> RecordStorage::load(std::string_view record, const Uuid& id) {
    const Descriptor descriptor = schema_.get(record);
    std::optional<Stored> stored = readConsistent(*descriptor, id);
    if (!stored) {
        return std::nullopt;
    }
    return kernel::Record::fromSnapshot(descriptor, stored->snapshot);
}

std::int64_t RecordStorage::version(std::string_view record, const Uuid& id) {
    return readVersion(*schema_.get(record), id);
}

std::vector<StoredRecord> RecordStorage::save(const kernel::Commit& commit, const Uuid& user,
                                              const std::vector<const ServerModule*>& modules,
                                              const SaveOptions& options) {
    if (user.isNil()) {
        throw StorageError("Не указан пользователь, сохраняющий запись");
    }
    if (commit.id.isNil()) {
        throw StorageError("Не указан id пакета");
    }
    const std::vector<kernel::ChangeSet>& changes = commit.changes;
    // Все пакеты блокируют записи в одном порядке, поэтому не ждут друг друга вечно.
    std::vector<std::size_t> order(changes.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    const auto key = [&changes](std::size_t index) {
        return std::tie(changes[index].record, changes[index].id);
    };
    std::sort(order.begin(), order.end(),
              [&key](std::size_t left, std::size_t right) { return key(left) < key(right); });
    for (std::size_t i = 1; i < order.size(); ++i) {
        if (key(order[i - 1]) == key(order[i])) {
            const kernel::ChangeSet& repeated = changes[order[i]];
            throw StorageError("Запись " + repeated.record + " " + repeated.id.toString() +
                               " встречается в пакете дважды");
        }
    }

    const kernel::DateTime time = kernel::DateTime::now();
    // В порядке блокировки, как и order.
    std::vector<Pending> items;
    items.reserve(changes.size());
    for (const std::size_t index : order) {
        items.push_back(prepare(changes[index]));
    }
    const bool checked = options.check == RecordCheck::Run;
    if (checked) {
        for (const Pending& item : items) {
            check(item.record);
        }
    }

    DatabaseTime database;
    PendingReader reader(*this, items, database);
    for (Pending& item : items) {
        if (!item.record.isModified()) {
            continue;
        }
        const kernel::ChangeSet sent = item.record.collectChanges();
        for (const ServerModule* module : modules) {
            callHandler(
                *module, "перед записью", item.original, database, options.handlerTimeLimit, [&] {
                    std::vector<kernel::ValidationError> errors =
                        module->beforeSave({item.original, item.record, user, time, reader});
                    if (item.record.id() != item.original.id() ||
                        item.record.version() != item.original.version() ||
                        &item.record.descriptor() != &item.original.descriptor()) {
                        throw kernel::KernelError("обработчик подменил запись другой");
                    }
                    return errors;
                });
        }
        item.changedByModule = item.record.collectChanges() != sent;
    }
    if (checked) {
        for (const Pending& item : items) {
            if (item.changedByModule) {
                check(item.record);
            }
        }
    }

    std::vector<Pending*> written;
    for (Pending& item : items) {
        if (item.record.isModified()) {
            write(item, commit.id, user, time);
            written.push_back(&item);
        }
    }
    SavedFinder finder(*this, database);
    for (const Pending* item : written) {
        for (const ServerModule* module : modules) {
            callHandler(
                *module, "после записи", item->record, database, options.handlerTimeLimit, [&] {
                    return module->afterSave({item->original, item->record, user, time, finder});
                });
        }
    }

    std::vector<std::size_t> places(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        places[order[i]] = i;
    }
    std::vector<StoredRecord> result;
    result.reserve(items.size());
    for (const std::size_t place : places) {
        Pending& item = items[place];
        result.push_back({std::move(item.record), item.changedByModule});
    }
    return result;
}

std::vector<CommittedRecord> RecordStorage::committed(const Uuid& commit) {
    std::vector<CommittedRecord> records;
    for (const Transaction::Row& row :
         transaction_.query(dialect_.selectCommit(), {dialect_.toText(commit)})) {
        CommittedRecord item;
        item.record = row.at(0).value();
        item.id = std::get<Uuid>(dialect_.fromText(row.at(1), ColumnKind::Uuid));
        item.stamp.version =
            std::get<std::int64_t>(dialect_.fromText(row.at(2), ColumnKind::Integer));
        item.stamp.user = std::get<Uuid>(dialect_.fromText(row.at(3), ColumnKind::Uuid));
        item.stamp.time =
            std::get<kernel::DateTime>(dialect_.fromText(row.at(4), ColumnKind::DateTime));
        records.push_back(std::move(item));
    }
    return records;
}

std::vector<RecordChange> RecordStorage::history(std::string_view record, const Uuid& id) {
    return readChanges(schema_.get(record)->name, id, 1);
}

std::optional<kernel::Record> RecordStorage::loadVersion(std::string_view record, const Uuid& id,
                                                         std::int64_t version) {
    const Descriptor descriptor = schema_.get(record);
    std::optional<Stored> stored = readConsistent(*descriptor, id);
    if (!stored || version < 1 || version > stored->snapshot.version) {
        return std::nullopt;
    }
    kernel::RecordSnapshot& snapshot = stored->snapshot;
    const std::int64_t current = snapshot.version;
    if (version == current) {
        return kernel::Record::fromSnapshot(descriptor, snapshot);
    }

    // Нужны все сохранения после version и само version: из него автор и время. Автор версии 1
    // есть в самой записи. Сохранения новее прочитанной записи пропускаются.
    std::vector<RecordChange> changes = readChanges(descriptor->name, id, version);
    changes.erase(
        std::remove_if(changes.begin(), changes.end(),
                       [current](const RecordChange& change) { return change.version > current; }),
        changes.end());
    const std::int64_t first =
        version == 1 && !changes.empty() && changes.front().version != 1 ? 2 : version;
    if (changes.size() != static_cast<std::size_t>(current - first + 1) ||
        (!changes.empty() && changes.front().version != first)) {
        return std::nullopt;
    }

    VersionBuilder builder(*descriptor, snapshot, stored->lines);
    for (auto change = changes.rbegin(); change != changes.rend() && change->version > version;
         ++change) {
        for (const ValueChange& value : change->values) {
            builder.undo(value);
        }
    }
    builder.fill(snapshot);
    snapshot.version = version;
    if (version == 1) {
        snapshot.audit->updatedBy = snapshot.audit->createdBy;
        snapshot.audit->updatedAt = snapshot.audit->createdAt;
    } else {
        snapshot.audit->updatedBy = changes.front().user;
        snapshot.audit->updatedAt = changes.front().time;
    }
    return kernel::Record::fromSnapshot(descriptor, snapshot);
}

RecordStorage::Pending RecordStorage::prepare(const kernel::ChangeSet& changes) {
    LineNumbers lines;
    kernel::Record original = lockRecord(schema_.get(changes.record), changes.id, lines);
    kernel::Record record = original;
    try {
        record.applyChanges(changes);
    } catch (const kernel::VersionConflict& conflict) {
        throw RecordConflict(changes.record, changes.id, conflict.expected(), conflict.actual());
    }
    return {std::move(original), std::move(lines), std::move(record)};
}

void RecordStorage::check(const kernel::Record& record) const {
    if (!record.isModified() || record.changesOnlyDeletionMark()) {
        return;
    }
    if (std::vector<kernel::ValidationError> errors = schema_.check(record); !errors.empty()) {
        throw ValidationFailed(record.descriptor().name, record.id(), std::move(errors));
    }
}

void RecordStorage::write(Pending& item, const Uuid& commit, const Uuid& user,
                          const kernel::DateTime& time) {
    kernel::Record& record = item.record;
    const kernel::Record& original = item.original;
    const kernel::RecordDescriptor& descriptor = record.descriptor();
    // Только то, что действительно отличается от записи в базе.
    const kernel::ChangeSet actual = record.collectChanges();
    const kernel::SaveStamp stamp{record.version() + 1, user, time};
    // При создании значения в журнал не пишутся: они лежат в самой записи.
    std::vector<ValueChange> journal;
    std::vector<ValueChange>* valueLog = record.isNew() ? nullptr : &journal;
    if (record.isNew()) {
        insertRecord(actual, stamp);
    } else {
        updateRecord(actual, stamp);
        if (actual.deleted) {
            journal.push_back({actual.record, std::nullopt, kDeletedColumn,
                               kernel::valueText(original.isDeleted()),
                               kernel::valueText(*actual.deleted)});
        }
        for (const kernel::FieldValue& field : actual.fields) {
            journal.push_back({actual.record, std::nullopt, field.field,
                               kernel::valueText(original.get(field.field)),
                               kernel::valueText(field.value)});
        }
    }
    for (const kernel::TablePartChange& part : actual.tableParts) {
        const auto descriptorOf = std::find_if(
            descriptor.tableParts.begin(), descriptor.tableParts.end(),
            [&part](const kernel::TablePartDescriptor& own) { return own.name == part.part; });
        saveTablePart(actual, part, original.tablePart(part.part), descriptorOf->fields,
                      item.lines[part.part], valueLog);
    }
    writeJournal(actual, stamp, commit, journal);
    record.acceptChanges(stamp);
}

std::optional<RecordStorage::Stored>
RecordStorage::readConsistent(const kernel::RecordDescriptor& descriptor, const Uuid& id) {
    while (true) {
        std::optional<kernel::RecordSnapshot> snapshot = readRecord(descriptor, id, RowLock::None);
        if (!snapshot) {
            return std::nullopt;
        }
        Stored stored{std::move(*snapshot), {}};
        stored.snapshot.tableParts = readTableParts(descriptor, id, stored.lines);
        // Запись и её строки читают разные запросы. Если между ними запись сохранил кто-то другой,
        // строки могут быть от новой версии: читаем заново.
        if (descriptor.tableParts.empty() ||
            readVersion(descriptor, id) == stored.snapshot.version) {
            return stored;
        }
    }
}

std::optional<kernel::RecordSnapshot>
RecordStorage::readRecord(const kernel::RecordDescriptor& descriptor, const Uuid& id,
                          RowLock lock) {
    const std::vector<std::string> columns = withFieldNames(
        {"version", kDeletedColumn, "created_by", "created_at", "updated_by", "updated_at"},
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
RecordStorage::readTableParts(const kernel::RecordDescriptor& descriptor, const Uuid& id,
                              LineNumbers& lines) {
    std::vector<kernel::TablePartSnapshot> parts;
    for (const kernel::TablePartDescriptor& part : descriptor.tableParts) {
        kernel::TablePartSnapshot snapshot{part.name};
        PartLines& numbers = lines[part.name];
        const std::string table = kernel::tablePartTableName(descriptor.name, part.name);
        const std::vector<std::string> columns =
            withFieldNames({"id", kLineNumberColumn}, part.fields);
        for (const Transaction::Row& row :
             transaction_.query(dialect_.selectPartRows(table, columns), {dialect_.toText(id)})) {
            const Uuid rowId = std::get<Uuid>(dialect_.fromText(row.at(0), ColumnKind::Uuid));
            numbers.emplace(
                rowId, std::get<std::int64_t>(dialect_.fromText(row.at(1), ColumnKind::Integer)));
            snapshot.rows.push_back({rowId, readFields(dialect_, row, part.fields, 2)});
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
kernel::Record RecordStorage::lockRecord(const Descriptor& descriptor, const Uuid& id,
                                         LineNumbers& lines) {
    std::optional<kernel::RecordSnapshot> snapshot =
        readRecord(*descriptor, id, RowLock::ForUpdate);
    if (!snapshot) {
        return kernel::Record::create(descriptor, id);
    }
    snapshot->tableParts = readTableParts(*descriptor, id, lines);
    return kernel::Record::fromSnapshot(descriptor, *snapshot);
}

std::vector<RecordChange> RecordStorage::readChanges(const std::string& record, const Uuid& id,
                                                     std::int64_t from) {
    const Transaction::Row parameters{record, dialect_.toText(id), std::to_string(from)};
    const auto uuidAt = [this](const Transaction::Row& row, std::size_t index) {
        return std::get<Uuid>(dialect_.fromText(row.at(index), ColumnKind::Uuid));
    };
    const auto versionAt = [this](const Transaction::Row& row) {
        return std::get<std::int64_t>(dialect_.fromText(row.at(0), ColumnKind::Integer));
    };

    std::vector<RecordChange> changes;
    std::map<std::int64_t, std::size_t> byVersion;
    for (const Transaction::Row& row : transaction_.query(dialect_.selectChanges(), parameters)) {
        RecordChange change;
        change.version = versionAt(row);
        change.commit = uuidAt(row, 1);
        change.user = uuidAt(row, 2);
        change.time =
            std::get<kernel::DateTime>(dialect_.fromText(row.at(3), ColumnKind::DateTime));
        byVersion.emplace(change.version, changes.size());
        changes.push_back(std::move(change));
    }
    for (const Transaction::Row& row :
         transaction_.query(dialect_.selectChangeValues(), parameters)) {
        ValueChange value;
        value.table = row.at(1).value();
        if (row.at(2)) {
            value.rowId = uuidAt(row, 2);
        }
        value.column = row.at(3).value();
        value.oldValue = row.at(4);
        value.newValue = row.at(5);
        changes.at(byVersion.at(versionAt(row))).values.push_back(std::move(value));
    }
    return changes;
}

void RecordStorage::insertRecord(const kernel::ChangeSet& changes, const kernel::SaveStamp& stamp) {
    ColumnValues values(dialect_);
    values.add("id", changes.id);
    values.add("version", stamp.version);
    values.add(kDeletedColumn, changes.deleted.value_or(false));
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
        values.add(kDeletedColumn, *changes.deleted);
    }
    values.add(changes.fields);
    values.updateIn(transaction_, changes.record, changes.id);
}

void RecordStorage::saveTablePart(const kernel::ChangeSet& changes,
                                  const kernel::TablePartChange& part,
                                  const kernel::TablePart& original, const kernel::FieldSet& fields,
                                  const PartLines& previous, std::vector<ValueChange>* journal) {
    const std::string table = kernel::tablePartTableName(changes.record, part.part);
    std::unordered_map<Uuid, const kernel::Row*> originalRows;
    for (const kernel::Row& row : original.rows()) {
        originalRows.emplace(row.id(), &row);
    }
    const auto addToJournal = [&](const Uuid& rowId, const std::string& column, const Value& before,
                                  const Value& after) {
        if (journal != nullptr) {
            journal->push_back(
                {table, rowId, column, kernel::valueText(before), kernel::valueText(after)});
        }
    };
    const auto numbers = assignLineNumbers(part.order ? *part.order : rowOrder(original), previous);

    for (const kernel::RowChange& row : part.rows) {
        ColumnValues values(dialect_);
        switch (row.kind) {
        case kernel::RowChangeKind::Removed: {
            transaction_.query(dialect_.deleteRow(table), {dialect_.toText(row.rowId)});
            addToJournal(row.rowId, kLineNumberColumn, previous.at(row.rowId), Value());
            const kernel::Row& removed = *originalRows.at(row.rowId);
            for (const kernel::FieldDescriptor& field : fields.all()) {
                if (const Value& value = removed.get(field.name); !kernel::isNull(value)) {
                    addToJournal(row.rowId, field.name, value, Value());
                }
            }
            break;
        }
        case kernel::RowChangeKind::Added:
            values.add("id", row.rowId);
            values.add("record_id", changes.id);
            values.add(kLineNumberColumn, numbers.at(row.rowId));
            values.add(row.fields);
            values.insertInto(transaction_, table);
            addToJournal(row.rowId, kLineNumberColumn, Value(), numbers.at(row.rowId));
            break;
        case kernel::RowChangeKind::Modified:
            values.add(row.fields);
            values.updateIn(transaction_, table, row.rowId);
            for (const kernel::FieldValue& field : row.fields) {
                addToJournal(row.rowId, field.field, originalRows.at(row.rowId)->get(field.field),
                             field.value);
            }
            break;
        }
    }
    // Оставшиеся строки, которые получили другой номер.
    for (const auto& [id, number] : numbers) {
        const auto before = previous.find(id);
        if (before != previous.end() && before->second != number) {
            ColumnValues values(dialect_);
            values.add(kLineNumberColumn, number);
            values.updateIn(transaction_, table, id);
            addToJournal(id, kLineNumberColumn, before->second, number);
        }
    }
}

void RecordStorage::writeJournal(const kernel::ChangeSet& changes, const kernel::SaveStamp& stamp,
                                 const Uuid& commit, const std::vector<ValueChange>& values) {
    const Uuid changeId = Uuid::generateV7();
    ColumnValues header(dialect_);
    header.add("id", changeId);
    header.add("record", changes.record);
    header.add("record_id", changes.id);
    header.add("version", stamp.version);
    header.add("commit_id", commit);
    header.add("changed_by", stamp.user);
    header.add("changed_at", stamp.time);
    header.insertInto(transaction_, kChangeTable);

    for (const ValueChange& value : values) {
        ColumnValues row(dialect_);
        row.add("change_id", changeId);
        row.add("table_name", value.table);
        row.add("row_id", value.rowId ? Value(*value.rowId) : Value());
        row.add("column_name", value.column);
        row.add("old_value", textValue(value.oldValue));
        row.add("new_value", textValue(value.newValue));
        row.insertInto(transaction_, kChangeValueTable);
    }
}

} // namespace platform::storage
