#include <platform/kernel/Error.hpp>
#include <platform/storage/RecordList.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace platform::storage {

namespace {

using kernel::Comparison;
using kernel::FieldKind;
using kernel::FieldType;
using kernel::KernelError;

[[noreturn]] void fail(const std::string& record, const std::string& message) {
    throw KernelError("Список " + record + ": " + message);
}

const kernel::FieldDescriptor& requireField(const kernel::RecordDescriptor& record,
                                            const std::string& name) {
    const kernel::FieldDescriptor* field = record.fields.find(name);
    if (field == nullptr) {
        fail(record.name, kernel::isServiceField(name)
                              ? "поле " + name + " служебное, указать его здесь нельзя"
                              : "нет поля " + name);
    }
    return *field;
}

void requireType(const kernel::RecordDescriptor& record, const std::string& name,
                 const FieldType& type, const kernel::Value& value) {
    if (const std::optional<std::string> error = type.check(value)) {
        fail(record.name, name + " - " + *error);
    }
}

void checkCondition(const kernel::RecordDescriptor& record,
                    const kernel::ListCondition& condition) {
    const std::string& name = condition.field;
    const FieldType type =
        name == kernel::kCreatedAt ? FieldType::dateTime() : requireField(record, name).type;
    const FieldKind kind = type.kind();
    switch (condition.comparison) {
    case Comparison::Empty:
    case Comparison::NotEmpty:
        return;
    case Comparison::Contains: {
        const auto* text = std::get_if<std::string>(&condition.value);
        if ((kind != FieldKind::String && kind != FieldKind::Text) || text == nullptr ||
            text->empty()) {
            fail(record.name, name + " - искать текст можно только в строке, и он не пуст");
        }
        // Не тип поля: искать можно и текст длиннее, чем помещается в нём.
        requireType(record, name, FieldType::text(), condition.value);
        return;
    }
    case Comparison::Greater:
    case Comparison::Less:
        if (kind == FieldKind::Reference || kind == FieldKind::Boolean) {
            fail(record.name, name + " - больше и меньше здесь не бывает");
        }
        break;
    case Comparison::Equal:
    case Comparison::NotEqual:
        break;
    }
    if (kernel::isNull(condition.value)) {
        fail(record.name, name + " - не указано значение условия");
    }
    requireType(record, name, type, condition.value);
}

// Тип колонки, по которой упорядочен список. nullopt - по id.
std::optional<FieldType> sortType(const kernel::RecordDescriptor& record, const std::string& name) {
    if (name == kernel::kRecordId) {
        return std::nullopt;
    }
    if (name == kernel::kCreatedAt) {
        return FieldType::dateTime();
    }
    const kernel::FieldDescriptor& field = requireField(record, name);
    if (!field.sortable) {
        fail(record.name, "по полю " + name + " сортировать нельзя");
    }
    return field.type;
}

ColumnKind columnKind(const kernel::RecordDescriptor& record, const std::string& name) {
    return fieldColumn(requireField(record, name)).type.kind;
}

// Строка и её место в списке.
struct PlacedRow {
    kernel::ListRow row;
    kernel::ListPosition position;
};

} // namespace

kernel::ListPage readList(Transaction& transaction, const SqlDialect& dialect,
                          const kernel::Schema& schema, const AccessRights& rights,
                          const kernel::ListQuery& query) {
    const auto record = schema.get(query.record);
    if (query.limit < 1 || query.limit > kernel::kMaxListRows) {
        fail(record->name, "в части может быть от 1 до " + std::to_string(kernel::kMaxListRows) +
                               " строк, а не " + std::to_string(query.limit));
    }
    if (query.conditions.size() > kernel::kMaxListConditions) {
        fail(record->name, "условий больше " + std::to_string(kernel::kMaxListConditions));
    }

    ListSelect select{.table = record->name,
                      .columns = {{"id"}, {"version"}, {"deleted"}, {kernel::kCreatedAt}},
                      .sort = query.sort.field,
                      .descending = query.sort.descending,
                      .withDeleted = query.withDeleted};
    const std::optional<FieldType> sorted = sortType(*record, query.sort.field);
    const bool byField = sorted && query.sort.field != kernel::kCreatedAt;
    if (byField) {
        select.columns.push_back({query.sort.field});
    }
    // Виды колонок после служебных: у поля с представлением их два.
    std::vector<std::pair<ColumnKind, std::optional<ColumnKind>>> kinds;
    for (const std::string& name : query.fields) {
        const kernel::FieldDescriptor& field = requireField(*record, name);
        if (std::count(query.fields.begin(), query.fields.end(), name) > 1) {
            fail(record->name, "поле " + name + " повторяется");
        }
        ListSelect::Column column{name};
        if (field.type.kind() == FieldKind::Text) {
            column.maxLength = kernel::kMaxListText;
        }
        std::optional<ColumnKind> presentation;
        if (field.type.kind() == FieldKind::Reference) {
            const auto target = schema.get(field.type.targetRecord());
            // Права на target не нужны (D-138).
            if (!target->presentation.empty()) {
                column.target = target->name;
                column.presentation = target->presentation;
                presentation = columnKind(*target, target->presentation);
            }
        }
        select.columns.push_back(std::move(column));
        kinds.emplace_back(columnKind(*record, name), presentation);
    }

    Transaction::Row values;
    for (const kernel::ListCondition& condition : query.conditions) {
        checkCondition(*record, condition);
        select.conditions.push_back({condition.field, condition.comparison});
        if (condition.comparison != Comparison::Empty &&
            condition.comparison != Comparison::NotEmpty) {
            values.push_back(dialect.toText(condition.value));
        }
    }
    if (query.after && sorted) {
        requireType(*record, query.sort.field, *sorted, query.after->value);
    }
    if (!rights.canRead(record->name)) {
        return {};
    }

    std::vector<PlacedRow> rows;
    // На строку больше, чем просили: по ней видно, что список не кончился.
    const std::size_t wanted = query.limit + 1;
    const auto read = [&](bool emptySort, bool after) {
        select.emptySort = emptySort;
        select.after = after;
        select.limit = wanted - rows.size();
        Transaction::Row parameters = values;
        if (after) {
            if (sorted && !emptySort) {
                parameters.push_back(dialect.toText(query.after->value));
            }
            parameters.push_back(dialect.toText(query.after->id));
        }
        for (const Transaction::Row& source :
             transaction.query(dialect.selectList(select), parameters)) {
            std::size_t index = 0;
            const auto take = [&](ColumnKind kind) {
                return dialect.fromText(source.at(index++), kind);
            };
            PlacedRow placed;
            kernel::ListRow& row = placed.row;
            row.id = std::get<kernel::Uuid>(take(ColumnKind::Uuid));
            row.version = std::get<std::int64_t>(take(ColumnKind::Integer));
            row.deleted = std::get<bool>(take(ColumnKind::Boolean));
            row.createdAt = std::get<kernel::DateTime>(take(ColumnKind::DateTime));
            placed.position.id = row.id;
            if (byField) {
                placed.position.value = take(columnKind(*record, query.sort.field));
            } else if (sorted) {
                placed.position.value = row.createdAt;
            }
            for (const auto& [kind, presentation] : kinds) {
                kernel::ListCell& cell = row.cells.emplace_back();
                cell.value = take(kind);
                if (presentation) {
                    cell.presentation = take(*presentation);
                }
            }
            rows.push_back(std::move(placed));
        }
    };

    // Пустые значения бывают только у полей, и они в конце списка.
    const bool inEmpty = query.after && byField && kernel::isNull(query.after->value);
    if (!inEmpty) {
        read(false, query.after.has_value());
    }
    if (byField && rows.size() < wanted) {
        read(true, inEmpty);
    }

    kernel::ListPage page;
    if (rows.size() == wanted) {
        rows.pop_back();
        page.next = rows.back().position;
    }
    page.rows.reserve(rows.size());
    for (PlacedRow& placed : rows) {
        page.rows.push_back(std::move(placed.row));
    }
    return page;
}

std::map<kernel::Uuid, kernel::Value> readPresentations(Transaction& transaction,
                                                        const SqlDialect& dialect,
                                                        const kernel::RecordDescriptor& record,
                                                        const std::vector<kernel::Uuid>& ids) {
    std::map<kernel::Uuid, kernel::Value> presentations;
    if (record.presentation.empty() || ids.empty()) {
        return presentations;
    }
    const ColumnKind kind = columnKind(record, record.presentation);
    Transaction::Row parameters;
    for (const kernel::Uuid& id : ids) {
        parameters.push_back(dialect.toText(id));
    }
    for (const Transaction::Row& row : transaction.query(
             dialect.selectByIds(record.name, {"id", record.presentation}, ids.size()),
             parameters)) {
        presentations.emplace(std::get<kernel::Uuid>(dialect.fromText(row.at(0), ColumnKind::Uuid)),
                              dialect.fromText(row.at(1), kind));
    }
    return presentations;
}

} // namespace platform::storage
