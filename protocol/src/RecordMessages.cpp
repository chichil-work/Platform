#include <platform/protocol/RecordMessages.hpp>
#include <platform/protocol/UuidBytes.hpp>
#include <platform/protocol/records.pb.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

namespace platform::protocol {

namespace {

// --- Kernel -> Protobuf ---

std::int64_t toMicroseconds(const kernel::DateTime& value) noexcept {
    return value.timePoint().time_since_epoch().count();
}

// Записывает в сообщение вариант kernel::Value.
struct ValueWriter {
    v1::Value& message;

    void operator()(std::monostate) const { message.mutable_null_value(); }
    void operator()(bool value) const { message.set_bool_value(value); }
    void operator()(std::int64_t value) const { message.set_integer_value(value); }
    void operator()(const kernel::Decimal& value) const {
        v1::DecimalValue& decimal = *message.mutable_decimal_value();
        decimal.set_coefficient(value.coefficient());
        decimal.set_scale(static_cast<std::uint32_t>(value.scale()));
    }
    void operator()(const std::string& value) const { message.set_string_value(value); }
    void operator()(const kernel::Date& value) const {
        message.set_date_value(
            static_cast<std::int32_t>(value.sysDays().time_since_epoch().count()));
    }
    void operator()(const kernel::DateTime& value) const {
        message.set_date_time_value(toMicroseconds(value));
    }
    void operator()(const kernel::Uuid& value) const { message.set_uuid_value(uuidToBytes(value)); }
};

// Сообщение - любое, у которого есть repeated FieldValue fields.
template <typename Message>
void writeFields(Message& message, const std::vector<kernel::FieldValue>& fields) {
    for (const kernel::FieldValue& field : fields) {
        v1::FieldValue& item = *message.add_fields();
        item.set_field(field.field);
        std::visit(ValueWriter{*item.mutable_value()}, field.value);
    }
}

v1::RowChangeKind toProto(kernel::RowChangeKind kind) noexcept {
    switch (kind) {
    case kernel::RowChangeKind::Added:
        return v1::ROW_CHANGE_KIND_ADDED;
    case kernel::RowChangeKind::Modified:
        return v1::ROW_CHANGE_KIND_MODIFIED;
    case kernel::RowChangeKind::Removed:
        return v1::ROW_CHANGE_KIND_REMOVED;
    }
    return v1::ROW_CHANGE_KIND_UNSPECIFIED;
}

constexpr std::array<std::pair<kernel::Comparison, v1::Comparison>, 7> kComparisons = {{
    {kernel::Comparison::Equal, v1::COMPARISON_EQUAL},
    {kernel::Comparison::NotEqual, v1::COMPARISON_NOT_EQUAL},
    {kernel::Comparison::Greater, v1::COMPARISON_GREATER},
    {kernel::Comparison::Less, v1::COMPARISON_LESS},
    {kernel::Comparison::Empty, v1::COMPARISON_EMPTY},
    {kernel::Comparison::NotEmpty, v1::COMPARISON_NOT_EMPTY},
    {kernel::Comparison::Contains, v1::COMPARISON_CONTAINS},
}};

v1::Comparison toProto(kernel::Comparison comparison) noexcept {
    const auto found =
        std::find_if(kComparisons.begin(), kComparisons.end(),
                     [comparison](const auto& pair) { return pair.first == comparison; });
    return found == kComparisons.end() ? v1::COMPARISON_UNSPECIFIED : found->second;
}

void writePosition(const kernel::ListPosition& position, v1::ListPosition& message) {
    std::visit(ValueWriter{*message.mutable_value()}, position.value);
    message.set_id(uuidToBytes(position.id));
}

// --- Protobuf -> Kernel ---

kernel::Uuid readUuid(const std::string& bytes) {
    const std::optional<kernel::Uuid> id = uuidFromBytes(bytes);
    if (!id) {
        throw ProtocolError("UUID должен быть из 16 байт, получено " +
                            std::to_string(bytes.size()));
    }
    return *id;
}

kernel::Decimal readDecimal(const v1::DecimalValue& message) {
    if (message.scale() > static_cast<std::uint32_t>(kernel::Decimal::kMaxDigits)) {
        throw ProtocolError("Неверный масштаб числа: " + std::to_string(message.scale()));
    }
    return kernel::Decimal(message.coefficient(), static_cast<int>(message.scale()));
}

kernel::Date readDate(std::int32_t daysFromEpoch) {
    constexpr std::chrono::sys_days kFirst{std::chrono::year{1} / std::chrono::January / 1};
    constexpr std::chrono::sys_days kLast{std::chrono::year{9999} / std::chrono::December / 31};
    const std::chrono::sys_days days{std::chrono::days{daysFromEpoch}};
    // Проверка до перевода в год-месяц-день: огромный год там молча превратился бы в допустимый.
    if (days < kFirst || days > kLast) {
        throw ProtocolError("Дата вне 0001-9999: " + std::to_string(daysFromEpoch) +
                            " дней от 1970-01-01");
    }
    return kernel::Date(days);
}

kernel::DateTime readDateTime(std::int64_t microseconds) {
    return kernel::DateTime(kernel::DateTime::TimePoint{std::chrono::microseconds{microseconds}});
}

kernel::Value readValue(const v1::Value& message) {
    switch (message.kind_case()) {
    case v1::Value::kNullValue:
        return std::monostate{};
    case v1::Value::kBoolValue:
        return message.bool_value();
    case v1::Value::kIntegerValue:
        return std::int64_t{message.integer_value()};
    case v1::Value::kDecimalValue:
        return readDecimal(message.decimal_value());
    case v1::Value::kStringValue:
        return message.string_value();
    case v1::Value::kDateValue:
        return readDate(message.date_value());
    case v1::Value::kDateTimeValue:
        return readDateTime(message.date_time_value());
    case v1::Value::kUuidValue:
        return readUuid(message.uuid_value());
    case v1::Value::KIND_NOT_SET:
        break;
    }
    throw ProtocolError("Значение не задано или неизвестного вида");
}

template <typename Message> std::vector<kernel::FieldValue> readFields(const Message& message) {
    std::vector<kernel::FieldValue> fields;
    fields.reserve(static_cast<std::size_t>(message.fields_size()));
    for (const v1::FieldValue& item : message.fields()) {
        fields.push_back({item.field(), readValue(item.value())});
    }
    return fields;
}

kernel::RowChangeKind readKind(v1::RowChangeKind kind) {
    switch (kind) {
    case v1::ROW_CHANGE_KIND_ADDED:
        return kernel::RowChangeKind::Added;
    case v1::ROW_CHANGE_KIND_MODIFIED:
        return kernel::RowChangeKind::Modified;
    case v1::ROW_CHANGE_KIND_REMOVED:
        return kernel::RowChangeKind::Removed;
    default:
        throw ProtocolError("Неизвестный вид изменения строки: " +
                            std::to_string(static_cast<int>(kind)));
    }
}

kernel::RecordSnapshot readSnapshot(const v1::RecordSnapshot& message) {
    kernel::RecordSnapshot snapshot;
    snapshot.record = message.record();
    snapshot.id = readUuid(message.id());
    snapshot.version = message.version();
    snapshot.deleted = message.deleted();
    if (message.has_audit()) {
        const v1::AuditInfo& audit = message.audit();
        snapshot.audit =
            kernel::AuditInfo{readUuid(audit.created_by()), readDateTime(audit.created_at()),
                              readUuid(audit.updated_by()), readDateTime(audit.updated_at())};
    }
    snapshot.fields = readFields(message);
    for (const v1::TablePartSnapshot& partMessage : message.table_parts()) {
        kernel::TablePartSnapshot part{partMessage.part()};
        for (const v1::RowSnapshot& row : partMessage.rows()) {
            part.rows.push_back({readUuid(row.id()), readFields(row)});
        }
        snapshot.tableParts.push_back(std::move(part));
    }
    return snapshot;
}

kernel::ChangeSet readChangeSet(const v1::ChangeSet& message) {
    kernel::ChangeSet changes;
    changes.record = message.record();
    changes.id = readUuid(message.id());
    changes.baseVersion = message.base_version();
    if (message.has_deleted()) {
        changes.deleted = message.deleted();
    }
    changes.fields = readFields(message);
    for (const v1::TablePartChange& partMessage : message.table_parts()) {
        kernel::TablePartChange part{partMessage.part()};
        for (const v1::RowChange& row : partMessage.rows()) {
            part.rows.push_back({readKind(row.kind()), readUuid(row.row_id()), readFields(row)});
        }
        if (partMessage.has_order()) {
            std::vector<kernel::Uuid> order;
            for (const std::string& id : partMessage.order().row_ids()) {
                order.push_back(readUuid(id));
            }
            part.order = std::move(order);
        }
        changes.tableParts.push_back(std::move(part));
    }
    return changes;
}

kernel::Comparison readComparison(v1::Comparison comparison) {
    const auto found =
        std::find_if(kComparisons.begin(), kComparisons.end(),
                     [comparison](const auto& pair) { return pair.second == comparison; });
    if (found == kComparisons.end()) {
        throw ProtocolError("Неизвестное условие списка: " +
                            std::to_string(static_cast<int>(comparison)));
    }
    return found->first;
}

kernel::ListPosition readPosition(const v1::ListPosition& message) {
    return {readValue(message.value()), readUuid(message.id())};
}

kernel::ListQuery readListQuery(const v1::List& message) {
    kernel::ListQuery query{.record = message.record(),
                            .fields = {message.fields().begin(), message.fields().end()},
                            .sort = {message.sort(), message.descending()},
                            .limit = message.limit(),
                            .withDeleted = message.with_deleted()};
    for (const v1::ListCondition& item : message.conditions()) {
        const kernel::Comparison comparison = readComparison(item.comparison());
        query.conditions.push_back({item.field(), comparison,
                                    item.has_value() ? readValue(item.value()) : kernel::Value{}});
    }
    if (message.has_after()) {
        query.after = readPosition(message.after());
    }
    return query;
}

kernel::ListPage readListPage(const v1::Listed& message) {
    kernel::ListPage page;
    page.rows.reserve(static_cast<std::size_t>(message.rows_size()));
    for (const v1::ListRow& item : message.rows()) {
        kernel::ListRow row{readUuid(item.id()), item.version(), item.deleted(),
                            readDateTime(item.created_at())};
        for (const v1::ListCell& cell : item.cells()) {
            row.cells.push_back({readValue(cell.value()), cell.has_presentation()
                                                              ? readValue(cell.presentation())
                                                              : kernel::Value{}});
        }
        page.rows.push_back(std::move(row));
    }
    if (message.has_next()) {
        page.next = readPosition(message.next());
    }
    return page;
}

} // namespace

void toMessage(const kernel::RecordSnapshot& snapshot, v1::RecordSnapshot& message) {
    message.set_record(snapshot.record);
    message.set_id(uuidToBytes(snapshot.id));
    message.set_version(snapshot.version);
    message.set_deleted(snapshot.deleted);
    if (snapshot.audit) {
        v1::AuditInfo& audit = *message.mutable_audit();
        audit.set_created_by(uuidToBytes(snapshot.audit->createdBy));
        audit.set_created_at(toMicroseconds(snapshot.audit->createdAt));
        audit.set_updated_by(uuidToBytes(snapshot.audit->updatedBy));
        audit.set_updated_at(toMicroseconds(snapshot.audit->updatedAt));
    }
    writeFields(message, snapshot.fields);
    for (const kernel::TablePartSnapshot& part : snapshot.tableParts) {
        v1::TablePartSnapshot& partMessage = *message.add_table_parts();
        partMessage.set_part(part.part);
        for (const kernel::RowSnapshot& row : part.rows) {
            v1::RowSnapshot& rowMessage = *partMessage.add_rows();
            rowMessage.set_id(uuidToBytes(row.id));
            writeFields(rowMessage, row.fields);
        }
    }
}

kernel::RecordSnapshot fromMessage(const v1::RecordSnapshot& message) {
    try {
        return readSnapshot(message);
    } catch (const kernel::KernelError& error) {
        throw ProtocolError(error.what());
    }
}

void toMessage(const kernel::ChangeSet& changes, v1::ChangeSet& message) {
    message.set_record(changes.record);
    message.set_id(uuidToBytes(changes.id));
    message.set_base_version(changes.baseVersion);
    if (changes.deleted) {
        message.set_deleted(*changes.deleted);
    }
    writeFields(message, changes.fields);
    for (const kernel::TablePartChange& part : changes.tableParts) {
        v1::TablePartChange& partMessage = *message.add_table_parts();
        partMessage.set_part(part.part);
        for (const kernel::RowChange& row : part.rows) {
            v1::RowChange& rowMessage = *partMessage.add_rows();
            rowMessage.set_kind(toProto(row.kind));
            rowMessage.set_row_id(uuidToBytes(row.rowId));
            writeFields(rowMessage, row.fields);
        }
        if (part.order) {
            // Создаёт вложенное сообщение и для пустого порядка.
            v1::RowOrder& order = *partMessage.mutable_order();
            for (const kernel::Uuid& id : *part.order) {
                order.add_row_ids(uuidToBytes(id));
            }
        }
    }
}

kernel::ChangeSet fromMessage(const v1::ChangeSet& message) {
    try {
        return readChangeSet(message);
    } catch (const kernel::KernelError& error) {
        throw ProtocolError(error.what());
    }
}

void toMessage(const Form& form, v1::Form& message) {
    message.set_kind(form.kind == FormKind::List ? v1::FORM_KIND_LIST : v1::FORM_KIND_RECORD);
    message.set_record(form.record);
    if (form.id) {
        message.set_id(uuidToBytes(*form.id));
    }
}

Form fromMessage(const v1::Form& message) {
    if (message.kind() == v1::FORM_KIND_RECORD) {
        return {FormKind::Record, message.record(), readUuid(message.id())};
    }
    if (message.kind() != v1::FORM_KIND_LIST || !message.id().empty()) {
        throw ProtocolError("Неизвестный вид формы");
    }
    return {FormKind::List, message.record()};
}

void toMessage(const Draft& draft, v1::Draft& message) {
    if (draft.base) {
        toMessage(*draft.base, *message.mutable_base());
    }
    toMessage(draft.changes, *message.mutable_changes());
    if (draft.commit) {
        message.set_commit_id(uuidToBytes(*draft.commit));
    }
    if (draft.postponed) {
        message.set_postponed_id(uuidToBytes(*draft.postponed));
    }
}

Draft fromMessage(const v1::Draft& message) {
    Draft draft;
    if (message.has_base()) {
        draft.base = fromMessage(message.base());
    }
    draft.changes = fromMessage(message.changes());
    if (!message.commit_id().empty()) {
        draft.commit = readUuid(message.commit_id());
    }
    if (!message.postponed_id().empty()) {
        draft.postponed = readUuid(message.postponed_id());
    }
    return draft;
}

void toMessage(const Postponed& postponed, v1::Postponed& message) {
    message.set_id(uuidToBytes(postponed.id));
    message.set_record(postponed.record);
    message.set_record_id(uuidToBytes(postponed.recordId));
    message.set_postponed_at(toMicroseconds(postponed.time));
}

Postponed fromMessage(const v1::Postponed& message) {
    try {
        return {readUuid(message.id()), message.record(), readUuid(message.record_id()),
                readDateTime(message.postponed_at())};
    } catch (const kernel::KernelError& error) {
        throw ProtocolError(error.what());
    }
}

void toMessage(const kernel::ListQuery& query, v1::List& message) {
    message.set_record(query.record);
    for (const std::string& field : query.fields) {
        message.add_fields(field);
    }
    for (const kernel::ListCondition& condition : query.conditions) {
        v1::ListCondition& item = *message.add_conditions();
        item.set_field(condition.field);
        item.set_comparison(toProto(condition.comparison));
        if (!kernel::isNull(condition.value)) {
            std::visit(ValueWriter{*item.mutable_value()}, condition.value);
        }
    }
    message.set_sort(query.sort.field);
    message.set_descending(query.sort.descending);
    if (query.after) {
        writePosition(*query.after, *message.mutable_after());
    }
    // Слишком большое число сервер отвергнет, а не примет за другое.
    message.set_limit(
        static_cast<std::uint32_t>(std::min<std::size_t>(query.limit, kernel::kMaxListRows + 1)));
    message.set_with_deleted(query.withDeleted);
}

kernel::ListQuery fromMessage(const v1::List& message) {
    try {
        return readListQuery(message);
    } catch (const kernel::KernelError& error) {
        throw ProtocolError(error.what());
    }
}

void toMessage(const kernel::ListPage& page, v1::Listed& message) {
    for (const kernel::ListRow& row : page.rows) {
        v1::ListRow& item = *message.add_rows();
        item.set_id(uuidToBytes(row.id));
        item.set_version(row.version);
        item.set_deleted(row.deleted);
        item.set_created_at(toMicroseconds(row.createdAt));
        for (const kernel::ListCell& cell : row.cells) {
            v1::ListCell& cellMessage = *item.add_cells();
            std::visit(ValueWriter{*cellMessage.mutable_value()}, cell.value);
            if (!kernel::isNull(cell.presentation)) {
                std::visit(ValueWriter{*cellMessage.mutable_presentation()}, cell.presentation);
            }
        }
    }
    if (page.next) {
        writePosition(*page.next, *message.mutable_next());
    }
}

kernel::ListPage fromMessage(const v1::Listed& message) {
    try {
        return readListPage(message);
    } catch (const kernel::KernelError& error) {
        throw ProtocolError(error.what());
    }
}

void toMessage(const std::vector<kernel::Value>& presentations, v1::Presentations& message) {
    for (const kernel::Value& presentation : presentations) {
        v1::Presentation& item = *message.add_results();
        if (!kernel::isNull(presentation)) {
            std::visit(ValueWriter{*item.mutable_value()}, presentation);
        }
    }
}

std::vector<kernel::Value> fromMessage(const v1::Presentations& message) {
    try {
        std::vector<kernel::Value> presentations;
        for (const v1::Presentation& item : message.results()) {
            presentations.push_back(item.has_value() ? readValue(item.value()) : kernel::Value{});
        }
        return presentations;
    } catch (const kernel::KernelError& error) {
        throw ProtocolError(error.what());
    }
}

void toMessage(const HistoryItem& item, v1::HistoryItem& message) {
    message.set_version(item.version);
    message.set_user_id(uuidToBytes(item.user));
    message.set_user_name(item.userName);
    message.set_time(toMicroseconds(item.time));
    for (const HistoryValue& value : item.values) {
        v1::HistoryValue& valueMessage = *message.add_values();
        valueMessage.set_part(value.part);
        if (value.rowId) {
            valueMessage.set_row_id(uuidToBytes(*value.rowId));
        }
        valueMessage.set_field(value.field);
        if (value.oldValue) {
            valueMessage.set_old_value(*value.oldValue);
        }
        if (value.newValue) {
            valueMessage.set_new_value(*value.newValue);
        }
    }
}

HistoryItem fromMessage(const v1::HistoryItem& message) {
    try {
        HistoryItem item{message.version(), readUuid(message.user_id()), message.user_name(),
                         readDateTime(message.time())};
        for (const v1::HistoryValue& valueMessage : message.values()) {
            HistoryValue& value = item.values.emplace_back();
            value.part = valueMessage.part();
            if (!valueMessage.row_id().empty()) {
                value.rowId = readUuid(valueMessage.row_id());
            }
            value.field = valueMessage.field();
            if (valueMessage.has_old_value()) {
                value.oldValue = valueMessage.old_value();
            }
            if (valueMessage.has_new_value()) {
                value.newValue = valueMessage.new_value();
            }
        }
        return item;
    } catch (const kernel::KernelError& error) {
        throw ProtocolError(error.what());
    }
}

} // namespace platform::protocol
