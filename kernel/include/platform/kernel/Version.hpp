#pragma once

#include <platform/kernel/Export.hpp>

#include <string_view>

namespace platform::kernel {

// Версия платформы в виде "major.minor.patch", задаётся в корневом CMakeLists.txt.
PLATFORM_KERNEL_EXPORT std::string_view version() noexcept;

} // namespace platform::kernel
