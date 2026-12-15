#include <platform/core/Version.hpp>

namespace platform::core {

std::string_view version() noexcept {
    return PLATFORM_VERSION;
}

} // namespace platform::core
