#include <platform/kernel/Version.hpp>

namespace platform::kernel {

std::string_view version() noexcept {
    return PLATFORM_VERSION;
}

} // namespace platform::kernel
