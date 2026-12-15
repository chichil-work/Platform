#pragma once

#include <string_view>

namespace platform::core {

// Версия платформы в виде "major.minor.patch", задаётся в корневом CMakeLists.txt.
std::string_view version() noexcept;

} // namespace platform::core
