#include "Console.hpp"
#include <platform/client/ServerConnection.hpp>
#include <platform/client/UserFiles.hpp>
#include <platform/kernel/Version.hpp>

#include <termios.h>
#include <unistd.h>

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

// Пароль не берётся из аргументов: их видно в ps и в истории команд. С терминала он вводится без
// отображения, иначе это первая строка ввода.
std::string readPassword(bool terminal) {
    termios previous{};
    if (terminal) {
        std::cerr << "Пароль: " << std::flush;
        tcgetattr(STDIN_FILENO, &previous);
        termios silent = previous;
        silent.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        tcsetattr(STDIN_FILENO, TCSANOW, &silent);
    }
    std::string password;
    const bool read = static_cast<bool>(std::getline(std::cin, password));
    if (terminal) {
        tcsetattr(STDIN_FILENO, TCSANOW, &previous);
        std::cerr << '\n';
    }
    if (!read) {
        throw std::runtime_error("Пароль не введён");
    }
    return password;
}

} // namespace

int main(int argc, char* argv[]) {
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
            std::cout << "Platform server " << connection.serverInfo().platformVersion << '\n';
            return 0;
        }
        if (arguments.size() == 6 && arguments[0] == "connect") {
            const bool terminal = isatty(STDIN_FILENO) != 0;
            const platform::client::ConsoleOptions options{
                {arguments[1], parsePort(arguments[2]), arguments[3]},
                arguments[4],
                arguments[5],
                terminal,
                platform::client::userDraftsFolder()};
            if (options.drafts.empty()) {
                std::cerr << "Домашний каталог неизвестен: несохранённое при выходе пропадёт\n";
            }
            // До подключения: у соединения без входа только 10 секунд.
            const std::string password = readPassword(terminal);
            return platform::client::runConsole(options, password, std::cin, std::cout, std::cerr);
        }
        std::cerr << "Неверная команда\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
