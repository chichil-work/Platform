#include <platform/kernel/Error.hpp>
#include <platform/kernel/RecordEdits.hpp>

#include <cstddef>
#include <unordered_map>
#include <utility>
#include <variant>

namespace platform::kernel {

namespace {

using RowsById = std::unordered_map<Uuid, const Row*>;

RowsById rowsById(const TablePart& part) {
    RowsById rows;
    rows.reserve(part.size());
    for (const Row& row : part.rows()) {
        rows.emplace(row.id(), &row);
    }
    return rows;
}

// nullptr, если строки нет.
const Row* find(const RowsById& rows, const Uuid& id) {
    const auto row = rows.find(id);
    return row == rows.end() ? nullptr : row->second;
}

std::vector<FieldValue> filledFields(const FieldSet& fields, const Row& row) {
    std::vector<FieldValue> result;
    for (const FieldDescriptor& field : fields.all()) {
        const Value& value = row.get(field.name);
        if (!isNull(value)) {
            result.push_back({field.name, value});
        }
    }
    return result;
}

// Поля записи или строки. original - nullptr, если исходной строки не было.
template <typename Fields>
void compareFields(const FieldSet& fields, const Fields* original, const Fields& edited,
                   const Fields& current, const std::string& part, const Uuid& rowId,
                   std::vector<RecordEdit>& edits) {
    for (const FieldDescriptor& field : fields.all()) {
        const Value base = original == nullptr ? Value{} : original->get(field.name);
        const Value& mine = edited.get(field.name);
        const Value& theirs = current.get(field.name);
        if (mine == base || mine == theirs) {
            continue;
        }
        RecordEdit edit;
        edit.kind = RecordEditKind::Field;
        edit.clash = theirs != base;
        edit.part = part;
        edit.rowId = rowId;
        edit.field = field.name;
        edit.base = base;
        edit.mine = mine;
        edit.theirs = theirs;
        edits.push_back(std::move(edit));
    }
}

RecordEdit rowEdit(RecordEditKind kind, bool clash, const TablePartDescriptor& part,
                   const Row& row) {
    RecordEdit edit;
    edit.kind = kind;
    edit.clash = clash;
    edit.part = part.name;
    edit.rowId = row.id();
    edit.row = filledFields(part.fields, row);
    return edit;
}

// Строки part, которые есть и в other, в порядке part.
std::vector<Uuid> commonRows(const TablePart& part, const RowsById& other) {
    std::vector<Uuid> ids;
    for (const Row& row : part.rows()) {
        if (other.contains(row.id())) {
            ids.push_back(row.id());
        }
    }
    return ids;
}

// Добавление и удаление строк порядком не считается.
bool isReordered(const TablePart& original, const TablePart& changed) {
    return commonRows(original, rowsById(changed)) != commonRows(changed, rowsById(original));
}

void compareTablePart(const TablePartDescriptor& descriptor, const TablePart& original,
                      const TablePart& edited, const TablePart& current,
                      std::vector<RecordEdit>& edits) {
    const RowsById originalRows = rowsById(original);
    const RowsById editedRows = rowsById(edited);
    const RowsById currentRows = rowsById(current);

    for (const Row& row : edited.rows()) {
        const Row* before = find(originalRows, row.id());
        const Row* now = find(currentRows, row.id());
        if (now != nullptr) {
            compareFields(descriptor.fields, before, row, *now, descriptor.name, row.id(), edits);
        } else if (before == nullptr) {
            edits.push_back(rowEdit(RecordEditKind::RowAdded, false, descriptor, row));
        } else if (filledFields(descriptor.fields, row) !=
                   filledFields(descriptor.fields, *before)) {
            // Пользователь правил строку, а на сервере её удалили.
            edits.push_back(rowEdit(RecordEditKind::RowAdded, true, descriptor, row));
        }
    }
    for (const Row& row : original.rows()) {
        const Row* now = find(currentRows, row.id());
        if (now == nullptr || editedRows.contains(row.id())) {
            continue;
        }
        const bool clash =
            filledFields(descriptor.fields, *now) != filledFields(descriptor.fields, row);
        edits.push_back(rowEdit(RecordEditKind::RowRemoved, clash, descriptor, *now));
    }

    // Строки переставили обе стороны - остаётся порядок новой версии.
    if (isReordered(original, edited) && !isReordered(original, current)) {
        RecordEdit edit;
        edit.kind = RecordEditKind::RowOrder;
        edit.part = descriptor.name;
        edit.order.reserve(edited.size());
        for (const Row& row : edited.rows()) {
            edit.order.push_back(row.id());
        }
        edits.push_back(std::move(edit));
    }
}

void applyField(Record& record, const RecordEdit& edit) {
    if (edit.part.empty()) {
        record.set(edit.field, edit.mine);
        return;
    }
    Row* row = record.tablePart(edit.part).findRow(edit.rowId);
    if (row == nullptr) {
        throw KernelError("Табличная часть \"" + edit.part +
                          "\": строка не найдена: " + edit.rowId.toString());
    }
    row->set(edit.field, edit.mine);
}

void applyOrder(TablePart& part, const std::vector<Uuid>& order) {
    std::size_t position = 0;
    for (const Uuid& id : order) {
        // Строку могли удалить на сервере, а её возврат пользователь не выбрал.
        if (part.findRow(id) != nullptr) {
            part.moveRow(id, position);
            ++position;
        }
    }
}

} // namespace

std::vector<RecordEdit> compareEdits(const std::shared_ptr<const RecordDescriptor>& descriptor,
                                     const RecordSnapshot& base, const ChangeSet& mine,
                                     const RecordSnapshot& theirs) {
    if (theirs.id != base.id) {
        throw KernelError("Record \"" + base.record + "\": сравниваются разные записи");
    }
    const Record original = Record::fromSnapshot(descriptor, base);
    Record edited = original;
    edited.applyChanges(mine);
    const Record current = Record::fromSnapshot(descriptor, theirs);

    std::vector<RecordEdit> edits;
    if (edited.isDeleted() != original.isDeleted() && edited.isDeleted() != current.isDeleted()) {
        // Совпадения не бывает: значений всего два.
        RecordEdit edit;
        edit.kind = RecordEditKind::DeletionMark;
        edit.base = original.isDeleted();
        edit.mine = edited.isDeleted();
        edit.theirs = current.isDeleted();
        edits.push_back(std::move(edit));
    }
    compareFields(descriptor->fields, &original, edited, current, std::string(), Uuid{}, edits);
    for (const TablePartDescriptor& part : descriptor->tableParts) {
        compareTablePart(part, original.tablePart(part.name),
                         std::as_const(edited).tablePart(part.name), current.tablePart(part.name),
                         edits);
    }
    return edits;
}

Record applyEdits(const std::shared_ptr<const RecordDescriptor>& descriptor,
                  const RecordSnapshot& theirs, const std::vector<RecordEdit>& chosen) {
    Record record = Record::fromSnapshot(descriptor, theirs);
    for (const RecordEdit& edit : chosen) {
        switch (edit.kind) {
        case RecordEditKind::DeletionMark: {
            const bool* deleted = std::get_if<bool>(&edit.mine);
            if (deleted == nullptr) {
                throw KernelError("Record \"" + theirs.record +
                                  "\": пометка удаления - не логическое значение");
            }
            record.setDeleted(*deleted);
            break;
        }
        case RecordEditKind::Field:
            applyField(record, edit);
            break;
        case RecordEditKind::RowAdded: {
            Row& row = record.tablePart(edit.part).addRow(edit.rowId);
            for (const FieldValue& field : edit.row) {
                row.set(field.field, field.value);
            }
            break;
        }
        case RecordEditKind::RowRemoved:
            record.tablePart(edit.part).removeRow(edit.rowId);
            break;
        case RecordEditKind::RowOrder:
            break;
        }
    }
    // Порядок - последним, когда все строки на месте.
    for (const RecordEdit& edit : chosen) {
        if (edit.kind == RecordEditKind::RowOrder) {
            applyOrder(record.tablePart(edit.part), edit.order);
        }
    }
    return record;
}

} // namespace platform::kernel
