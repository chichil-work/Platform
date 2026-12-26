#pragma once

#include <platform/kernel/Export.hpp>

#include <stdexcept>

namespace platform::kernel {

// Базовый класс всех ошибок Kernel.
class PLATFORM_KERNEL_EXPORT KernelError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

} // namespace platform::kernel
