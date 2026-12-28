#pragma once

#include <platform/client/ConnectionTypes.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace platform::client {

// Первый файл списка, которого в folder нет или который там другой. nullopt - все на месте. Лишние
// файлы в folder не мешают.
std::optional<std::string> differentFile(const std::filesystem::path& folder,
                                         const std::vector<DeliveryFile>& files);

} // namespace platform::client
