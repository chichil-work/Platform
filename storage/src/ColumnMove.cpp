#include "FieldTypeText.hpp"
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/ColumnMove.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace platform::storage {

namespace {

constexpr std::size_t kMaxCandidates = 3;

// Таблица schema: сам Record или его табличная часть.
struct Place {
    std::shared_ptr<const kernel::RecordDescriptor> record;
    // nullptr - таблица самого Record.
    const kernel::TablePartDescriptor* part = nullptr;

    const kernel::FieldSet& fields() const {
        return part != nullptr ? part->fields : record->fields;
    }
};

std::optional<Place> findPlace(const kernel::Schema& schema, const std::string& table) {
    for (const auto& record : schema.records()) {
        if (record->name == table) {
            return Place{record};
        }
        for (const kernel::TablePartDescriptor& part : record->tableParts) {
            if (kernel::tablePartTableName(record->name, part.name) == table) {
                return Place{record, &part};
            }
        }
    }
    return std::nullopt;
}

const TableDefinition* findTable(const std::vector<TableDefinition>& tables,
                                 const std::string& name) {
    const auto found =
        std::find_if(tables.begin(), tables.end(),
                     [&name](const TableDefinition& table) { return table.name == name; });
    return found == tables.end() ? nullptr : &*found;
}

const ColumnDefinition* findColumn(const std::vector<TableDefinition>& tables,
                                   const std::string& table, const std::string& column) {
    const TableDefinition* definition = findTable(tables, table);
    if (definition == nullptr) {
        return nullptr;
    }
    const auto found =
        std::find_if(definition->columns.begin(), definition->columns.end(),
                     [&column](const ColumnDefinition& item) { return item.name == column; });
    return found == definition->columns.end() ? nullptr : &*found;
}

std::int64_t toCount(const std::optional<std::string>& text) {
    return text ? std::stoll(*text) : 0;
}

std::int64_t countFilled(Transaction& transaction, const SqlDialect& dialect,
                         const std::string& table, const std::string& column) {
    return toCount(transaction.query(dialect.countRows(table, dialect.filled(column))).at(0).at(0));
}

// Сколько правок нужно, чтобы из одного имени получить другое.
std::size_t editDistance(const std::string& from, const std::string& to) {
    std::vector<std::size_t> previous(to.size() + 1);
    std::vector<std::size_t> current(to.size() + 1);
    for (std::size_t j = 0; j <= to.size(); ++j) {
        previous[j] = j;
    }
    for (std::size_t i = 1; i <= from.size(); ++i) {
        current[0] = i;
        for (std::size_t j = 1; j <= to.size(); ++j) {
            const std::size_t replace = previous[j - 1] + (from[i - 1] == to[j - 1] ? 0U : 1U);
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1, replace});
        }
        std::swap(previous, current);
    }
    return previous[to.size()];
}

kernel::Uuid uuidOf(const std::optional<std::string>& text) {
    const std::optional<kernel::Uuid> id = text ? kernel::Uuid::parse(*text) : std::nullopt;
    if (!id) {
        throw StorageError("Неверный id строки: " + text.value_or("NULL"));
    }
    return *id;
}

// Проверенный перенос: где колонка и поле и как переводятся значения.
struct Resolved {
    Place place;
    ColumnDefinition target;
    MoveQuery query;
};

Resolved resolve(Transaction& transaction, const SqlDialect& dialect, const kernel::Schema& schema,
                 const ColumnMove& move) {
    const std::string name = move.table + "." + move.column;
    std::optional<Place> place = findPlace(schema, move.table);
    if (!place) {
        throw StorageError("Нет таблицы " + move.table + " у Record и табличных частей");
    }
    const std::vector<DeletedObject> deleted = deletedObjects(transaction, dialect);
    if (std::none_of(deleted.begin(), deleted.end(), [&move](const DeletedObject& object) {
            return object.table == move.table && object.column == move.column;
        })) {
        throw StorageError(name + " - не удалённая колонка. Удалённые: platform_server "
                                  "deleted-columns ИМЯ");
    }
    if (place->fields().find(move.field) == nullptr) {
        throw StorageError("У таблицы " + move.table + " нет поля " + move.field);
    }
    const std::vector<TableDefinition> actual = transaction.readTables();
    const ColumnDefinition* source = findColumn(actual, move.table, move.column);
    const Target expected = targetOf(schema, {});
    const ColumnDefinition* target = findColumn(expected.tables, move.table, move.field);
    if (source == nullptr || target == nullptr) {
        throw StorageError("Нет колонки " + name + " или поля " + move.field +
                           ": сначала реорганизуйте базу");
    }
    std::optional<Conversion> conversion = dialect.moveValue(*source, *target);
    if (!conversion) {
        throw StorageError("Значения " + name + " (" + detail::fieldTypeText(*source) +
                           ") в поле " + move.field + " (" + detail::fieldTypeText(*target) +
                           ") не переводятся");
    }
    return {std::move(*place), *target,
            MoveQuery{move.table, move.column, move.field, move.overwrite, std::move(*conversion)}};
}

} // namespace

std::vector<DeletedColumn> deletedColumns(Transaction& transaction, const SqlDialect& dialect,
                                          const kernel::Schema& schema) {
    const std::vector<TableDefinition> actual = transaction.readTables();
    const Target expected = targetOf(schema, {});
    std::vector<DeletedColumn> columns;
    for (DeletedObject& object : deletedObjects(transaction, dialect)) {
        if (object.column.empty()) {
            continue;
        }
        const std::optional<Place> place = findPlace(schema, object.table);
        const ColumnDefinition* source = findColumn(actual, object.table, object.column);
        if (!place || source == nullptr) {
            continue;
        }
        DeletedColumn item{std::move(object)};
        for (const kernel::FieldDescriptor& field : place->fields().all()) {
            const ColumnDefinition* target =
                findColumn(expected.tables, item.column.table, field.name);
            if (target != nullptr && dialect.moveValue(*source, *target)) {
                item.fields.push_back(
                    {field.name, countFilled(transaction, dialect, item.column.table, field.name)});
            }
        }
        const DeletedObject& deleted = item.column;
        const auto rank = [&deleted](const FieldCandidate& candidate) {
            const bool original = deleted.reason == DeletionReason::TypeChange &&
                                  candidate.field == deleted.originalName;
            return std::make_tuple(!original, candidate.filled != 0,
                                   editDistance(deleted.originalName, candidate.field),
                                   candidate.field);
        };
        std::sort(item.fields.begin(), item.fields.end(),
                  [&rank](const FieldCandidate& left, const FieldCandidate& right) {
                      return rank(left) < rank(right);
                  });
        if (item.fields.size() > kMaxCandidates) {
            item.fields.resize(kMaxCandidates);
        }
        columns.push_back(std::move(item));
    }
    return columns;
}

MoveCounts planMove(Transaction& transaction, const SqlDialect& dialect,
                    const kernel::Schema& schema, const ColumnMove& move) {
    const Resolved resolved = resolve(transaction, dialect, schema, move);
    const std::vector<Transaction::Row> rows = transaction.query(dialect.countMove(resolved.query));
    const Transaction::Row& row = rows.at(0);
    return {toCount(row.at(0)), toCount(row.at(1)), toCount(row.at(2)), toCount(row.at(3)),
            toCount(row.at(4))};
}

MoveCounts moveColumn(Transaction& transaction, const SqlDialect& dialect,
                      const kernel::Schema& schema, const ColumnMove& move,
                      const kernel::Uuid& user, const std::vector<const ServerModule*>& modules) {
    MoveCounts counts = planMove(transaction, dialect, schema, move);
    const Resolved resolved = resolve(transaction, dialect, schema, move);
    const kernel::TablePartDescriptor* part = resolved.place.part;

    // id строки, у табличной части - и записи, и значение в типе поля.
    const std::vector<Transaction::Row> rows =
        transaction.query(dialect.selectMove(resolved.query, part != nullptr));

    RecordStorage records(transaction, dialect, schema);
    const std::string& recordName = resolved.place.record->name;
    std::map<kernel::Uuid, kernel::Record> changed;
    for (const Transaction::Row& row : rows) {
        const kernel::Uuid rowId = uuidOf(row.at(0));
        const kernel::Uuid recordId = part != nullptr ? uuidOf(row.at(1)) : rowId;
        kernel::Value converted = dialect.fromText(row.back(), resolved.target.type.kind);

        auto found = changed.find(recordId);
        if (found == changed.end()) {
            std::optional<kernel::Record> loaded = records.load(recordName, recordId);
            if (!loaded) {
                throw StorageError("Нет записи " + recordName + " " + recordId.toString());
            }
            found = changed.emplace(recordId, std::move(*loaded)).first;
        }
        kernel::Record& record = found->second;
        if (part == nullptr) {
            record.set(move.field, std::move(converted));
            continue;
        }
        kernel::Row* line = record.tablePart(part->name).findRow(rowId);
        if (line == nullptr) {
            throw StorageError("Нет строки " + rowId.toString() + " в " + move.table);
        }
        line->set(move.field, std::move(converted));
    }

    kernel::Commit commit{kernel::Uuid::generateV7()};
    for (const auto& item : changed) {
        commit.changes.push_back(item.second.collectChanges());
    }
    if (!commit.changes.empty()) {
        records.save(commit, user, modules, {.check = RecordCheck::Skip});
    }
    counts.records = static_cast<std::int64_t>(commit.changes.size());
    return counts;
}

} // namespace platform::storage
