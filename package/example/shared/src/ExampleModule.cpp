#include <platform/example/ExampleModule.hpp>
#include <platform/example/records/Note.hpp>
#include <platform/kernel/ModuleEntry.hpp>

#include <string>

namespace platform::example {

// Имя модуля и модули, от которых он зависит.
kernel::ModuleDescriptor ExampleModule::descriptor() const {
    return {"example", {"platform"}};
}

// Сюда приходят записи всех Record базы, поэтому сначала - свои ли это. Обязательные поля уже
// заполнены.
std::vector<kernel::ValidationError> ExampleModule::check(const kernel::Record& record) const {
    if (record.descriptor().name != Note::kRecordName) {
        return {};
    }
    const std::string title = record.get(Note::kTitle).value_or("");
    if (!title.empty() && title.back() == '.') {
        return {{std::string(Note::kTitle.name), "Точка в конце заголовка не нужна"}};
    }
    return {};
}

} // namespace platform::example

PLATFORM_SHARED_MODULE(example, platform::example::ExampleModule)
