#include <platform/kernel/Error.hpp>
#include <platform/kernel/RecordDescriptor.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace platform::kernel {

namespace {

// Служебные колонки, которые платформа добавляет в таблицы сама.
constexpr std::array<std::string_view, 9> kServiceFields = {
    "id",         "version",    "deleted",   "created_by",  "created_at",
    "updated_by", "updated_at", "record_id", "line_number",
};

constexpr bool isLowerLetter(char symbol) noexcept {
    return symbol >= 'a' && symbol <= 'z';
}

constexpr bool isNameSymbol(char symbol) noexcept {
    return isLowerLetter(symbol) || (symbol >= '0' && symbol <= '9') || symbol == '_';
}

} // namespace

bool isServiceField(std::string_view name) noexcept {
    return std::find(kServiceFields.begin(), kServiceFields.end(), name) != kServiceFields.end();
}

bool isValidName(std::string_view name) noexcept {
    return !name.empty() && name.size() <= kMaxNameLength && isLowerLetter(name.front()) &&
           std::all_of(name.begin(), name.end(), isNameSymbol) &&
           name.find("__") == std::string_view::npos;
}

bool isValidModuleName(std::string_view name) noexcept {
    constexpr std::size_t kMaxLength = 16;
    return isValidName(name) && name.size() <= kMaxLength &&
           name.find('_') == std::string_view::npos;
}

std::string tablePartTableName(std::string_view record, std::string_view part) {
    return std::string(record) + "__" + std::string(part);
}

bool hasModulePrefix(std::string_view name, std::string_view module) noexcept {
    return name.size() > module.size() + 1 && name.starts_with(module) &&
           name[module.size()] == '_';
}

FieldSet::FieldSet(std::vector<FieldDescriptor> fields) {
    fields_.reserve(fields.size());
    for (FieldDescriptor& field : fields) {
        add(std::move(field));
    }
}

void FieldSet::add(FieldDescriptor field) {
    if (!isValidName(field.name)) {
        throw KernelError("Неверное имя поля: \"" + field.name + "\"");
    }
    if (isServiceField(field.name)) {
        throw KernelError("Имя поля зарезервировано платформой: \"" + field.name + "\"");
    }
    if (find(field.name) != nullptr || isPreviousName(field.name)) {
        throw KernelError("Поле уже есть: \"" + field.name + "\"");
    }
    for (const std::string& previous : field.previousNames) {
        const std::string place = "прежнее имя поля \"" + field.name + "\": \"" + previous + "\"";
        if (!isValidName(previous) || isServiceField(previous)) {
            throw KernelError("Неверное " + place);
        }
        if (previous == field.name || find(previous) != nullptr || isPreviousName(previous) ||
            std::count(field.previousNames.begin(), field.previousNames.end(), previous) > 1) {
            throw KernelError("Уже занято " + place);
        }
    }
    fields_.push_back(std::move(field));
}

bool FieldSet::isPreviousName(std::string_view name) const noexcept {
    return std::any_of(fields_.begin(), fields_.end(), [name](const FieldDescriptor& field) {
        return std::find(field.previousNames.begin(), field.previousNames.end(), name) !=
               field.previousNames.end();
    });
}

const std::vector<FieldDescriptor>& FieldSet::all() const noexcept {
    return fields_;
}

std::size_t FieldSet::size() const noexcept {
    return fields_.size();
}

std::optional<std::size_t> FieldSet::indexOf(std::string_view name) const noexcept {
    for (std::size_t i = 0; i < fields_.size(); ++i) {
        if (fields_[i].name == name) {
            return i;
        }
    }
    return std::nullopt;
}

const FieldDescriptor* FieldSet::find(std::string_view name) const noexcept {
    const std::optional<std::size_t> index = indexOf(name);
    return index ? &fields_[*index] : nullptr;
}

const TablePartDescriptor*
RecordDescriptor::findTablePart(std::string_view partName) const noexcept {
    for (const TablePartDescriptor& part : tableParts) {
        if (part.name == partName) {
            return &part;
        }
    }
    return nullptr;
}

} // namespace platform::kernel
