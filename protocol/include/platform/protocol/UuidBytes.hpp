#pragma once

#include <platform/kernel/Uuid.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace platform::protocol {

// Uuid в сообщениях - 16 байт.
std::string uuidToBytes(const kernel::Uuid& id);
// nullopt, если не 16 байт.
std::optional<kernel::Uuid> uuidFromBytes(std::string_view bytes);

} // namespace platform::protocol
