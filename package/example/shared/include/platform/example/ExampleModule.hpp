#pragma once

#include <platform/kernel/Module.hpp>

#include <vector>

namespace platform::example {

class ExampleModule final : public kernel::Module {
public:
    kernel::ModuleDescriptor descriptor() const override;
    // Создаёт platform_add_records по файлам shared/src/records.
    std::vector<kernel::RecordDescriptor> records() const override;
    // Проверка перед сохранением: её выполняют и клиент, и сервер.
    std::vector<kernel::ValidationError> check(const kernel::Record& record) const override;
};

} // namespace platform::example
