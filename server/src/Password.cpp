#include "Password.hpp"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace platform::server {

namespace {

constexpr int kCostLog2 = 15;
constexpr std::uint64_t kBlockSize = 8;
constexpr std::uint64_t kParallelism = 1;
constexpr std::size_t kSaltBytes = 16;
constexpr std::size_t kHashBytes = 32;
// Больше, чем нужно scrypt с этими параметрами: 128 * N * r = 32 МиБ.
constexpr std::uint64_t kMaxMemory = 64ULL * 1024 * 1024;
constexpr std::string_view kScheme = "scrypt";

struct Parameters {
    int costLog2 = kCostLog2;
    std::uint64_t blockSize = kBlockSize;
    std::uint64_t parallelism = kParallelism;
    std::vector<unsigned char> salt;
    std::vector<unsigned char> hash;
};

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

std::vector<unsigned char> derive(std::string_view password, const Parameters& parameters,
                                  std::size_t size) {
    std::vector<unsigned char> key(size);
    const std::uint64_t cost = std::uint64_t{1} << parameters.costLog2;
    if (EVP_PBE_scrypt(password.data(), password.size(), parameters.salt.data(),
                       parameters.salt.size(), cost, parameters.blockSize, parameters.parallelism,
                       kMaxMemory, key.data(), key.size()) != 1) {
        throw std::runtime_error("Не удалось посчитать хеш пароля");
    }
    return key;
}

// Разбирает "scrypt$N$r$p$соль$хеш" со степенью N. nullopt - текст не такой.
std::optional<Parameters> parse(const std::string& text) {
    std::vector<std::string_view> parts;
    std::string_view rest = text;
    for (std::size_t dollar = rest.find('$'); dollar != std::string_view::npos;
         dollar = rest.find('$')) {
        parts.push_back(rest.substr(0, dollar));
        rest.remove_prefix(dollar + 1);
    }
    parts.push_back(rest);
    if (parts.size() != 6 || parts[0] != kScheme) {
        return std::nullopt;
    }
    // Только параметры, которые записывает hashPassword: чужой текст не заставит считать дольше.
    if (parts[1] != std::to_string(kCostLog2) || parts[2] != std::to_string(kBlockSize) ||
        parts[3] != std::to_string(kParallelism)) {
        return std::nullopt;
    }
    Parameters parameters;
    std::optional<std::vector<unsigned char>> salt = fromBase64(parts[4]);
    std::optional<std::vector<unsigned char>> hash = fromBase64(parts[5]);
    if (!salt || !hash || salt->empty() || hash->size() != kHashBytes) {
        return std::nullopt;
    }
    parameters.salt = std::move(*salt);
    parameters.hash = std::move(*hash);
    return parameters;
}

// Для сверки без хеша: та же работа, что с настоящим.
const Parameters& dummy() {
    static const Parameters parameters{.costLog2 = kCostLog2,
                                       .blockSize = kBlockSize,
                                       .parallelism = kParallelism,
                                       .salt = std::vector<unsigned char>(kSaltBytes, 0),
                                       .hash = std::vector<unsigned char>(kHashBytes, 0)};
    return parameters;
}

} // namespace

std::string hashPassword(std::string_view password) {
    Parameters parameters;
    parameters.salt.resize(kSaltBytes);
    if (RAND_bytes(parameters.salt.data(), static_cast<int>(parameters.salt.size())) != 1) {
        throw std::runtime_error("Не удалось получить случайную соль");
    }
    parameters.hash = derive(password, parameters, kHashBytes);
    return std::string(kScheme) + "$" + std::to_string(kCostLog2) + "$" +
           std::to_string(kBlockSize) + "$" + std::to_string(kParallelism) + "$" +
           toBase64(parameters.salt) + "$" + toBase64(parameters.hash);
}

bool verifyPassword(std::string_view password, const std::optional<std::string>& hash) {
    const std::optional<Parameters> parsed = hash ? parse(*hash) : std::nullopt;
    const Parameters& parameters = parsed ? *parsed : dummy();
    const std::vector<unsigned char> key = derive(password, parameters, kHashBytes);
    return parsed && CRYPTO_memcmp(key.data(), parameters.hash.data(), key.size()) == 0;
}

} // namespace platform::server
