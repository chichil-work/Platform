#pragma once

#include <stdexcept>

namespace platform::kernel {

// Базовый класс всех ошибок Kernel.
class KernelError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

} // namespace platform::kernel
