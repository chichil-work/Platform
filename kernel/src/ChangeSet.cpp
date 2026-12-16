#include <platform/kernel/ChangeSet.hpp>

namespace platform::kernel {

VersionConflict::VersionConflict(std::int64_t expected, std::int64_t actual)
    : KernelError("Конфликт версий: изменения сделаны от версии " + std::to_string(expected) +
                  ", текущая версия " + std::to_string(actual)),
      expected_(expected), actual_(actual) {}

std::int64_t VersionConflict::expected() const noexcept {
    return expected_;
}

std::int64_t VersionConflict::actual() const noexcept {
    return actual_;
}

} // namespace platform::kernel
