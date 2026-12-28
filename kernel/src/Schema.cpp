#include <platform/kernel/Error.hpp>
#include <platform/kernel/Module.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Schema.hpp>

#include <algorithm>
#include <exception>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace platform::kernel {

namespace {

std::string describeType(const FieldType& type) {
    switch (type.kind()) {
    case FieldKind::Boolean:
        return "boolean";
    case FieldKind::Integer:
        return "integer";
    case FieldKind::Decimal:
        return "decimal(" + std::to_string(type.precision()) + "," + std::to_string(type.scale()) +
               ")";
    case FieldKind::String:
        return "string(" + std::to_string(type.maxLength()) + ")";
    case FieldKind::Text:
        return "text";
    case FieldKind::Date:
        return "date";
    case FieldKind::DateTime:
        return "datetime";
    case FieldKind::Reference:
        return "reference(" + type.targetRecord() + ")";
    }
    throw KernelError("Неизвестный тип поля");
}

std::string joinSorted(std::vector<std::string> lines) {
    std::sort(lines.begin(), lines.end());
    std::string text;
    for (const std::string& line : lines) {
        text += line;
    }
    return text;
}

std::string describeFields(const FieldSet& fields) {
    std::vector<std::string> lines;
    for (const FieldDescriptor& field : fields.all()) {
        lines.push_back("field " + field.name + " " + describeType(field.type) +
                        (field.required ? " required" : "") +
                        (field.sortable ? " sortable\n" : "\n"));
    }
    return joinSorted(std::move(lines));
}

std::string describeRecord(const RecordDescriptor& record) {
    std::vector<std::string> parts;
    for (const TablePartDescriptor& part : record.tableParts) {
        parts.push_back("part " + part.name + "\n" + describeFields(part.fields));
    }
    return "record " + record.name + "\n" + describeFields(record.fields) +
           joinSorted(std::move(parts));
}

} // namespace

std::string describeSchema(const Schema& schema) {
    std::vector<std::string> records;
    for (const auto& record : schema.records()) {
        records.push_back(describeRecord(*record));
    }
    return joinSorted(std::move(records));
}

const std::vector<ModuleDescriptor>& Schema::modules() const noexcept {
    return modules_;
}

const std::vector<std::shared_ptr<const RecordDescriptor>>& Schema::records() const noexcept {
    return records_;
}

std::shared_ptr<const RecordDescriptor> Schema::find(std::string_view name) const noexcept {
    for (const auto& record : records_) {
        if (record->name == name) {
            return record;
        }
    }
    return nullptr;
}

std::shared_ptr<const RecordDescriptor> Schema::findRenamed(std::string_view name) const noexcept {
    if (auto same = find(name)) {
        return same;
    }
    for (const auto& record : records_) {
        for (const std::string& previous : record->previousNames) {
            if (previous == name) {
                return record;
            }
        }
    }
    return nullptr;
}

std::shared_ptr<const RecordDescriptor> Schema::get(std::string_view name) const {
    auto record = find(name);
    if (!record) {
        throw KernelError("Record не найден в схеме: \"" + std::string(name) + "\"");
    }
    return record;
}

std::vector<ValidationError> Schema::check(const Record& record) const {
    std::vector<ValidationError> errors = record.validate();
    if (!errors.empty()) {
        return errors;
    }
    for (const Module* module : checks_) {
        const auto broken = [&](const std::string& reason) {
            return ModuleError(module->descriptor().name, "проверка " + record.descriptor().name +
                                                              " " + record.id().toString() + ": " +
                                                              reason);
        };
        try {
            std::vector<ValidationError> found = module->check(record);
            std::move(found.begin(), found.end(), std::back_inserter(errors));
        } catch (const std::exception& error) {
            throw broken(error.what());
        } catch (...) {
            throw broken("неизвестное исключение");
        }
    }
    return errors;
}

} // namespace platform::kernel
