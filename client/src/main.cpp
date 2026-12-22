#include <platform/client/ServerConnection.hpp>
#include <platform/kernel/Version.hpp>

#include <charconv>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

std::uint16_t parsePort(const std::string& text) {
    std::uint16_t port = 0;
    const char* end = text.data() + text.size();
    const auto [parsed, error] = std::from_chars(text.data(), end, port);
    if (error != std::errc() || parsed != end || port == 0) {
        throw std::invalid_argument("Порт - целое число от 1 до 65535");
    }
    return port;
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        const std::vector<std::string> arguments(argv + 1, argv + argc);
        std::cout << "Platform client " << platform::kernel::version() << '\n';
        if (arguments.empty()) {
            std::cout << "Проверить связь с сервером:\n"
                         "  platform_client server-info АДРЕС ПОРТ СЕРТИФИКАТ\n";
            return 0;
        }
        if (arguments.size() != 4 || arguments[0] != "server-info") {
            std::cerr << "Неверная команда\n";
            return 1;
        }
        platform::client::ServerConnection connection(
            {arguments[1], parsePort(arguments[2]), arguments[3]});
        std::cout << "Platform server " << connection.serverInfo().platformVersion << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
