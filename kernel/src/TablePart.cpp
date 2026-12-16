#include <platform/kernel/Error.hpp>
#include <platform/kernel/TablePart.hpp>

#include <algorithm>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

namespace platform::kernel {

Row::Row(const Uuid& id, FieldValues values) : id_(id), values_(std::move(values)) {}

const Uuid& Row::id() const noexcept {
    return id_;
}

const Value& Row::get(std::string_view name) const {
    return values_.get(name);
}

void Row::set(std::string_view name, Value value) {
    values_.set(name, std::move(value));
}

TablePart::TablePart(std::shared_ptr<const TablePartDescriptor> descriptor)
    : descriptor_(std::move(descriptor)) {}

const std::string& TablePart::name() const noexcept {
    return descriptor_->name;
}

std::size_t TablePart::size() const noexcept {
    return rows_.size();
}

const std::vector<Row>& TablePart::rows() const noexcept {
    return rows_;
}

Row& TablePart::addRow() {
    return addRow(Uuid::generateV7());
}

Row& TablePart::addRow(const Uuid& id) {
    if (id.isNil()) {
        throw KernelError("Табличная часть \"" + name() + "\": нулевой id строки");
    }
    if (findRow(id) != nullptr) {
        throw KernelError("Табличная часть \"" + name() + "\": строка уже есть: " + id.toString());
    }

    const auto removed = std::find_if(removedRows_.begin(), removedRows_.end(),
                                      [&id](const Row& row) { return row.id() == id; });
    if (removed == removedRows_.end()) {
        rows_.push_back(Row(id, FieldValues(fieldSet())));
    } else {
        rows_.push_back(*removed);
        rows_.back().values_.clear();
        removedRows_.erase(removed);
    }
    return rows_.back();
}

Row* TablePart::findRow(const Uuid& id) noexcept {
    for (Row& row : rows_) {
        if (row.id() == id) {
            return &row;
        }
    }
    return nullptr;
}

void TablePart::removeRow(const Uuid& id) {
    const std::size_t index = requireRow(id);
    const auto row = std::next(rows_.begin(), static_cast<std::ptrdiff_t>(index));
    if (std::find(originalIds_.begin(), originalIds_.end(), row->id()) != originalIds_.end()) {
        removedRows_.push_back(*row);
    }
    rows_.erase(row);
}

void TablePart::moveRow(const Uuid& id, std::size_t index) {
    const std::size_t from = requireRow(id);
    if (index >= rows_.size()) {
        throw KernelError("Табличная часть \"" + name() + "\": нет места с номером " +
                          std::to_string(index));
    }
    const auto at = [this](std::size_t position) {
        return std::next(rows_.begin(), static_cast<std::ptrdiff_t>(position));
    };
    if (from < index) {
        std::rotate(at(from), at(from + 1), at(index + 1));
    } else {
        std::rotate(at(index), at(from), at(from + 1));
    }
}

void TablePart::load(const std::vector<RowSnapshot>& rows) {
    std::unordered_set<Uuid> ids;
    for (const RowSnapshot& row : rows) {
        if (row.id.isNil() || !ids.insert(row.id).second) {
            throw KernelError("Табличная часть \"" + name() +
                              "\": нулевой или повторный id строки: " + row.id.toString());
        }
        rows_.push_back(Row(row.id, FieldValues(fieldSet(), row.fields)));
        originalIds_.push_back(row.id);
    }
}

bool TablePart::hasOriginalOrder() const noexcept {
    return std::equal(rows_.begin(), rows_.end(), originalIds_.begin(), originalIds_.end(),
                      [](const Row& row, const Uuid& id) { return row.id() == id; });
}

bool TablePart::isModified() const noexcept {
    return !hasOriginalOrder() || std::any_of(rows_.begin(), rows_.end(), [](const Row& row) {
        return row.values_.isModified();
    });
}

std::optional<TablePartChange> TablePart::collectChanges() const {
    if (!isModified()) {
        return std::nullopt;
    }

    std::vector<Uuid> order;
    order.reserve(rows_.size());
    for (const Row& row : rows_) {
        order.push_back(row.id());
    }
    const std::unordered_set<Uuid> currentIds(order.begin(), order.end());
    const std::unordered_set<Uuid> originalIds(originalIds_.begin(), originalIds_.end());

    TablePartChange change{name()};
    for (const Uuid& id : originalIds_) {
        if (!currentIds.contains(id)) {
            change.rows.push_back({RowChangeKind::Removed, id});
        }
    }
    for (const Row& row : rows_) {
        if (!originalIds.contains(row.id())) {
            change.rows.push_back({RowChangeKind::Added, row.id(), row.values_.filledFields()});
        } else if (row.values_.isModified()) {
            change.rows.push_back({RowChangeKind::Modified, row.id(), row.values_.changedFields()});
        }
    }
    if (!hasOriginalOrder()) {
        change.order = std::move(order);
    }
    return change;
}

void TablePart::applyChanges(const TablePartChange& change) {
    std::unordered_set<Uuid> changedIds;
    bool needsOrder = false;
    for (const RowChange& row : change.rows) {
        if (!changedIds.insert(row.rowId).second) {
            throw KernelError("Табличная часть \"" + name() +
                              "\": строка повторяется в изменениях: " + row.rowId.toString());
        }
        switch (row.kind) {
        case RowChangeKind::Added:
            addRow(row.rowId).values_.assign(row.fields);
            needsOrder = true;
            break;
        case RowChangeKind::Modified:
            rows_[requireRow(row.rowId)].values_.assign(row.fields);
            break;
        case RowChangeKind::Removed:
            if (!row.fields.empty()) {
                throw KernelError("Табличная часть \"" + name() +
                                  "\": у удалённой строки есть поля: " + row.rowId.toString());
            }
            removeRow(row.rowId);
            needsOrder = true;
            break;
        }
    }

    if (change.order) {
        applyOrder(*change.order);
    } else if (needsOrder) {
        throw KernelError("Табличная часть \"" + name() + "\": не задан порядок строк");
    }
}

void TablePart::applyOrder(const std::vector<Uuid>& order) {
    std::unordered_map<Uuid, std::size_t> positions;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        positions.emplace(rows_[i].id(), i);
    }

    std::vector<Row> ordered;
    ordered.reserve(rows_.size());
    for (const Uuid& id : order) {
        const auto position = positions.find(id);
        if (position == positions.end()) {
            throw KernelError("Табличная часть \"" + name() +
                              "\": в порядке строк лишний или повторный id: " + id.toString());
        }
        ordered.push_back(std::move(rows_[position->second]));
        positions.erase(position);
    }
    if (!positions.empty()) {
        throw KernelError("Табличная часть \"" + name() + "\": в порядке указаны не все строки");
    }
    rows_ = std::move(ordered);
}

void TablePart::acceptChanges() {
    originalIds_.clear();
    for (Row& row : rows_) {
        row.values_.acceptChanges();
        originalIds_.push_back(row.id());
    }
    removedRows_.clear();
}

std::size_t TablePart::requireRow(const Uuid& id) const {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].id() == id) {
            return i;
        }
    }
    throw KernelError("Табличная часть \"" + name() + "\": строка не найдена: " + id.toString());
}

std::shared_ptr<const FieldSet> TablePart::fieldSet() const noexcept {
    // Указатель на поля внутри описания, который держит живым всё описание.
    return {descriptor_, &descriptor_->fields};
}

} // namespace platform::kernel
