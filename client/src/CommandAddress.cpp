#include <platform/client/CommandAddress.hpp>

#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <system_error>

namespace platform::client {

std::uint16_t parsePort(std::string_view text) {
    std::uint16_t port = 0;
    const char* end = text.data() + text.size();
    const auto [parsed, error] = std::from_chars(text.data(), end, port);
    if (error != std::errc() || parsed != end || port == 0) {
        throw std::invalid_argument("Порт - целое число от 1 до 65535");
    }
    return port;
}

ServerAddress commandAddress(const std::vector<std::string>& arguments) {
    return {arguments.at(1), parsePort(arguments.at(2)), arguments.at(3)};
}

} // namespace platform::client
