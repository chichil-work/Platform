#pragma once

#include <platform/kernel/Module.hpp>

#include <vector>

namespace platform::client {

// Общие части модулей, с которыми собран клиент, в порядке platform_add_module; модуля platform
// среди них нет. Определение создаёт CMake (D-086).
std::vector<const kernel::Module*> clientModules();

} // namespace platform::client
