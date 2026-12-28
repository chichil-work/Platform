#include "OwnFiles.hpp"

#include <platform/passport/FileHash.hpp>

namespace platform::client {

std::optional<std::string> differentFile(const std::filesystem::path& folder,
                                         const std::vector<DeliveryFile>& files) {
    for (const DeliveryFile& file : files) {
        // Путь в сообщении - в UTF-8, а std::filesystem под Windows принял бы его за ANSI.
        const std::filesystem::path path(std::u8string(file.path.begin(), file.path.end()));
        if (passport::fileSha256(folder / path) != passport::toHex(file.sha256)) {
            return file.path;
        }
    }
    return std::nullopt;
}

} // namespace platform::client
