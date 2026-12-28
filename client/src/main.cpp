#include "Console.hpp"
#include "Terminal.hpp"
#include <platform/client/ClientModules.hpp>
#include <platform/client/ServerConnection.hpp>
#include <platform/client/UserFiles.hpp>
#include <platform/kernel/Version.hpp>

#include <charconv>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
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

// Пароль не берётся из аргументов: их видно в ps и в истории команд. С терминала он вводится без
// отображения, иначе это первая строка ввода.
std::string readPassword(platform::client::Terminal& terminal) {
    if (terminal.isInteractive()) {
        std::cerr << "Пароль: " << std::flush;
    }
    const std::optional<std::string> password = terminal.readHiddenLine();
    if (terminal.isInteractive()) {
        std::cerr << '\n';
    }
    if (!password) {
        throw std::runtime_error("Пароль не введён");
    }
    return *password;
}

} // namespace

int main(int argc, char* argv[]) {
    platform::client::Terminal terminal;
    try {
        const std::vector<std::string> arguments(argv + 1, argv + argc);
        std::cout << "Platform client " << platform::kernel::version() << '\n';
        if (arguments.empty()) {
            std::cout << "Проверить связь с сервером:\n"
                         "  platform_client server-info АДРЕС ПОРТ СЕРТИФИКАТ\n"
                         "Работать с информационной базой:\n"
                         "  platform_client connect АДРЕС ПОРТ СЕРТИФИКАТ БАЗА ЛОГИН\n";
            return 0;
        }
        if (arguments.size() == 4 && arguments[0] == "server-info") {
            platform::client::ServerConnection connection(
                {arguments[1], parsePort(arguments[2]), arguments[3]});
            const platform::client::ServerInfo server = connection.serverInfo();
            std::cout << "Platform server " << server.platformVersion << '\n';
            if (!server.clientVersion.empty()) {
                std::cout << "Клиент в поставке сервера: " << server.clientVersion << '\n';
            }
            return 0;
        }
        if (arguments.size() == 6 && arguments[0] == "connect") {
            const platform::client::ConsoleOptions options{
                {arguments[1], parsePort(arguments[2]), arguments[3]},
                arguments[4],
                arguments[5],
                terminal.isInteractive(),
                platform::client::userDraftsFolder(),
                platform::client::schemaFrom(platform::client::loadClientModules(
                    platform::passport::defaultModulesFolder()))};
            if (options.drafts.empty()) {
                std::cerr << "Домашний каталог неизвестен: несохранённое при выходе пропадёт\n";
            }
            // До подключения: у соединения без входа только 10 секунд.
            const std::string password = readPassword(terminal);
            return platform::client::runConsole(options, password, terminal.input(), std::cout,
                                                std::cerr);
        }
        std::cerr << "Неверная команда\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
