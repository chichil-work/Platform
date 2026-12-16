#include <platform/kernel/Error.hpp>
#include <platform/kernel/FieldValues.hpp>

namespace platform::kernel {

FieldValues::FieldValues(std::shared_ptr<const FieldSet> fields)
    : fields_(std::move(fields)), original_(fields_->size()), current_(fields_->size()) {}

FieldValues::FieldValues(std::shared_ptr<const FieldSet> fields,
                         const std::vector<FieldValue>& values)
    : FieldValues(std::move(fields)) {
    assign(values);
    acceptChanges();
}

const Value& FieldValues::get(std::string_view name) const {
    return current_[requireIndex(name)];
}

void FieldValues::set(std::string_view name, Value value) {
    setAt(requireIndex(name), std::move(value));
}

void FieldValues::clear() noexcept {
    for (Value& value : current_) {
        value = std::monostate{};
    }
}

void FieldValues::assign(const std::vector<FieldValue>& values) {
    std::vector<bool> assigned(fields_->size(), false);
    for (const FieldValue& item : values) {
        const std::size_t index = requireIndex(item.field);
        if (assigned[index]) {
            throw KernelError("Поле \"" + item.field + "\" повторяется");
        }
        assigned[index] = true;
        setAt(index, item.value);
    }
}

void FieldValues::acceptChanges() {
    original_ = current_;
}

bool FieldValues::isModified() const noexcept {
    return current_ != original_;
}

std::vector<FieldValue> FieldValues::changedFields() const {
    std::vector<FieldValue> result;
    for (std::size_t i = 0; i < current_.size(); ++i) {
        if (current_[i] != original_[i]) {
            result.push_back({fields_->all()[i].name, current_[i]});
        }
    }
    return result;
}

std::vector<FieldValue> FieldValues::filledFields() const {
    std::vector<FieldValue> result;
    for (std::size_t i = 0; i < current_.size(); ++i) {
        if (!isNull(current_[i])) {
            result.push_back({fields_->all()[i].name, current_[i]});
        }
    }
    return result;
}

std::vector<std::string> FieldValues::missingFields() const {
    std::vector<std::string> result;
    for (std::size_t i = 0; i < current_.size(); ++i) {
        const FieldDescriptor& field = fields_->all()[i];
        if (field.required && isNull(current_[i])) {
            result.push_back(field.name);
        }
    }
    return result;
}

std::size_t FieldValues::requireIndex(std::string_view name) const {
    const std::optional<std::size_t> index = fields_->indexOf(name);
    if (!index) {
        throw KernelError("Поле не найдено: \"" + std::string(name) + "\"");
    }
    return *index;
}

void FieldValues::setAt(std::size_t index, Value value) {
    const FieldDescriptor& field = fields_->all()[index];
    if (const std::optional<std::string> error = field.type.check(value)) {
        throw KernelError("Поле \"" + field.name + "\": " + *error);
    }
    current_[index] = std::move(value);
}

void FieldValues::failKeyType(std::string_view name) {
    throw KernelError("Поле \"" + std::string(name) + "\": тип ключа не совпадает с типом поля");
}

} // namespace platform::kernel
