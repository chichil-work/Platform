#pragma once

#include <platform/kernel/Export.hpp>

#include <stdexcept>
#include <string>
#include <utility>

namespace platform::kernel {

// Базовый класс всех ошибок Kernel.
class PLATFORM_KERNEL_EXPORT KernelError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Ошибка в коде модуля (D-119): исключение из его проверки или обработчика. Данные ни при чём,
// чинит её автор модуля, поэтому это не KernelError.
class PLATFORM_KERNEL_EXPORT ModuleError : public std::runtime_error {
public:
    // details - для администратора: где случилось и что.
    ModuleError(std::string module, const std::string& details)
        : std::runtime_error("Ошибка в модуле " + module + ": " + details),
          module_(std::move(module)) {}

    const std::string& module() const noexcept { return module_; }

private:
    std::string module_;
};

} // namespace platform::kernel
