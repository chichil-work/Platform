#include "OwnFiles.hpp"

#include <platform/passport/FileHash.hpp>

namespace platform::client {

std::filesystem::path pathOf(const std::string& listed) {
    return std::u8string(listed.begin(), listed.end());
}

std::optional<std::string> differentFile(const std::filesystem::path& folder,
                                         const std::vector<DeliveryFile>& files) {
    for (const DeliveryFile& file : files) {
        if (passport::fileSha256(folder / pathOf(file.path)) != passport::toHex(file.sha256)) {
            return file.path;
        }
    }
    return std::nullopt;
}

} // namespace platform::client
