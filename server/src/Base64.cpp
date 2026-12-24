#include "Base64.hpp"

#include <openssl/evp.h>

#include <cstddef>

namespace platform::server {

std::string toBase64(const std::vector<unsigned char>& bytes) {
    std::string text(4 * ((bytes.size() + 2) / 3), '\0');
    std::vector<unsigned char> encoded(text.size() + 1);
    const int length =
        EVP_EncodeBlock(encoded.data(), bytes.data(), static_cast<int>(bytes.size()));
    text.assign(encoded.begin(), encoded.begin() + length);
    return text;
}

std::optional<std::vector<unsigned char>> fromBase64(std::string_view text) {
    if (text.empty() || text.size() % 4 != 0) {
        return std::nullopt;
    }
    std::vector<unsigned char> bytes(text.size() / 4 * 3);
    const std::vector<unsigned char> input(text.begin(), text.end());
    const int length = EVP_DecodeBlock(bytes.data(), input.data(), static_cast<int>(input.size()));
    if (length < 0) {
        return std::nullopt;
    }
    // EVP_DecodeBlock считает и байты дополнения "=".
    const std::size_t padding = text.ends_with("==") ? 2 : text.ends_with("=") ? 1 : 0;
    bytes.resize(static_cast<std::size_t>(length) - padding);
    return bytes;
}

} // namespace platform::server
