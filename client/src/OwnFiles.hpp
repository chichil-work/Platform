#pragma once

#include <platform/client/ConnectionTypes.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace platform::client {

// Путь из списка файлов: там он в UTF-8, а std::filesystem под Windows принял бы его за ANSI.
std::filesystem::path pathOf(const std::string& listed);

// Первый файл списка, которого в folder нет или который там другой. nullopt - все на месте. Лишние
// файлы в folder не мешают.
std::optional<std::string> differentFile(const std::filesystem::path& folder,
                                         const std::vector<DeliveryFile>& files);

} // namespace platform::client
