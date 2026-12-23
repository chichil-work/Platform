#include <platform/protocol/UuidBytes.hpp>

#include <algorithm>
#include <cstdint>

namespace platform::protocol {

std::string uuidToBytes(const kernel::Uuid& id) {
    const kernel::Uuid::Bytes& bytes = id.bytes();
    return std::string(bytes.begin(), bytes.end());
}

std::optional<kernel::Uuid> uuidFromBytes(std::string_view bytes) {
    kernel::Uuid::Bytes id{};
    if (bytes.size() != id.size()) {
        return std::nullopt;
    }
    std::transform(bytes.begin(), bytes.end(), id.begin(),
                   [](char byte) { return static_cast<std::uint8_t>(byte); });
    return kernel::Uuid(id);
}

} // namespace platform::protocol
