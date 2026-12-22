#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/RecordCodec.hpp>

#include <openssl/evp.h>

#include <algorithm>
#include <array>

namespace platform::protocol {

std::string schemaFingerprint(const kernel::Schema& schema) {
    const std::string text = kernel::describeSchema(schema);
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int size = 0;
    if (EVP_Digest(text.data(), text.size(), digest.data(), &size, EVP_sha256(), nullptr) != 1) {
        throw ProtocolError("Не удалось посчитать отпечаток схемы");
    }
    std::string fingerprint(size, '\0');
    std::transform(digest.begin(), digest.begin() + size, fingerprint.begin(),
                   [](unsigned char byte) { return static_cast<char>(byte); });
    return fingerprint;
}

} // namespace platform::protocol
