#include <platform/kernel/Uuid.hpp>

#include <chrono>
#include <mutex>
#include <random>

namespace platform::kernel {

namespace {

constexpr std::size_t kTextLength = 36;
constexpr std::uint32_t kMaxCounter = 0xFFF;
constexpr std::uint32_t kInitialCounterMask = 0x7FF;

constexpr bool isDashBefore(std::size_t byteIndex) noexcept {
    return byteIndex == 4 || byteIndex == 6 || byteIndex == 8 || byteIndex == 10;
}

constexpr int hexValue(char symbol) noexcept {
    if (symbol >= '0' && symbol <= '9') {
        return symbol - '0';
    }
    if (symbol >= 'a' && symbol <= 'f') {
        return symbol - 'a' + 10;
    }
    if (symbol >= 'A' && symbol <= 'F') {
        return symbol - 'A' + 10;
    }
    return -1;
}

std::uint64_t currentMilliseconds() {
    const auto sinceEpoch = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(sinceEpoch).count());
}

class UuidV7Generator {
public:
    Uuid next() {
        const std::lock_guard lock(mutex_);

        const std::uint64_t now = currentMilliseconds();
        if (now > milliseconds_) {
            milliseconds_ = now;
            counter_ = initialCounter();
        } else if (counter_ < kMaxCounter) {
            // Та же миллисекунда, или системные часы пошли назад.
            ++counter_;
        } else {
            ++milliseconds_;
            counter_ = initialCounter();
        }

        Uuid::Bytes bytes{};
        for (std::size_t i = 0; i < 6; ++i) {
            bytes[i] = static_cast<std::uint8_t>(milliseconds_ >> (40 - 8 * i));
        }
        bytes[6] = static_cast<std::uint8_t>(0x70U | (counter_ >> 8U));
        bytes[7] = static_cast<std::uint8_t>(counter_);

        const std::uint64_t high = random_();
        const std::uint64_t low = random_();
        const std::uint64_t tail = (high << 32U) | low;
        for (std::size_t i = 0; i < 8; ++i) {
            bytes[8 + i] = static_cast<std::uint8_t>(tail >> (56 - 8 * i));
        }
        bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3FU) | 0x80U);

        return Uuid(bytes);
    }

private:
    std::uint32_t initialCounter() { return random_() & kInitialCounterMask; }

    std::mutex mutex_;
    std::random_device random_;
    std::uint64_t milliseconds_ = 0;
    std::uint32_t counter_ = 0;
};

} // namespace

Uuid Uuid::generateV7() {
    static UuidV7Generator generator;
    return generator.next();
}

std::optional<Uuid> Uuid::parse(std::string_view text) noexcept {
    if (text.size() != kTextLength) {
        return std::nullopt;
    }

    Bytes bytes{};
    std::size_t position = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (isDashBefore(i)) {
            if (text[position] != '-') {
                return std::nullopt;
            }
            ++position;
        }
        const int high = hexValue(text[position]);
        const int low = hexValue(text[position + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        bytes[i] = static_cast<std::uint8_t>(high * 16 + low);
        position += 2;
    }
    return Uuid(bytes);
}

bool Uuid::isNil() const noexcept {
    return *this == Uuid{};
}

const Uuid::Bytes& Uuid::bytes() const noexcept {
    return bytes_;
}

std::string Uuid::toString() const {
    constexpr std::string_view kDigits = "0123456789abcdef";

    std::string text;
    text.reserve(kTextLength);
    for (std::size_t i = 0; i < bytes_.size(); ++i) {
        if (isDashBefore(i)) {
            text.push_back('-');
        }
        const std::size_t byte = bytes_[i];
        text.push_back(kDigits[byte / 16]);
        text.push_back(kDigits[byte % 16]);
    }
    return text;
}

} // namespace platform::kernel

std::size_t
std::hash<platform::kernel::Uuid>::operator()(const platform::kernel::Uuid& uuid) const noexcept {
    // FNV-1a
    std::uint64_t result = 14695981039346656037ULL;
    for (const std::uint8_t byte : uuid.bytes()) {
        result ^= byte;
        result *= 1099511628211ULL;
    }
    return static_cast<std::size_t>(result);
}
