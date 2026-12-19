#pragma once

#include <platform/storage/ModuleEntry.hpp>

#include <vector>

namespace platform::server {

// Точки входа модулей, с которыми собран сервер, в порядке platform_add_module. Определение
// создаёт CMake (D-058).
std::vector<const storage::ModuleEntry*> moduleEntries();

} // namespace platform::server
