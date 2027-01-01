#include <platform/client/CommandAddress.hpp>

#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <system_error>

namespace platform::client {

ServerAddress commandAddress(const std::vector<std::string>& arguments) {
    const std::string& text = arguments.at(2);
    std::uint16_t port = 0;
    const char* end = text.data() + text.size();
    const auto [parsed, error] = std::from_chars(text.data(), end, port);
    if (error != std::errc() || parsed != end || port == 0) {
        throw std::invalid_argument("Порт - целое число от 1 до 65535");
    }
    return {arguments.at(1), port, arguments.at(3)};
}

} // namespace platform::client
