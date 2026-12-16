#include <platform/kernel/Error.hpp>
#include <platform/kernel/Schema.hpp>

namespace platform::kernel {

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

std::shared_ptr<const RecordDescriptor> Schema::get(std::string_view name) const {
    auto record = find(name);
    if (!record) {
        throw KernelError("Record не найден в схеме: \"" + std::string(name) + "\"");
    }
    return record;
}

} // namespace platform::kernel
