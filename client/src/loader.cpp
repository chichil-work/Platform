#include "DeliveryConnection.hpp"
#include "InstallClient.hpp"
#include "RunProgram.hpp"
#include "Terminal.hpp"
#include <platform/client/CommandAddress.hpp>
#include <platform/client/RestartCode.hpp>
#include <platform/client/UserFiles.hpp>

#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using platform::client::DeliveryConnection;
using platform::client::DeliveryFile;

namespace {

constexpr const char* kHelp = "Ставит клиента той версии, что нужна серверу, и запускает его.\n"
                              "Проверить связь с сервером:\n"
                              "  platform server-info АДРЕС ПОРТ СЕРТИФИКАТ\n"
                              "Работать с информационной базой:\n"
                              "  platform connect АДРЕС ПОРТ СЕРТИФИКАТ БАЗА ЛОГИН\n";

// Возвращает каталог нужной версии. Соединения к концу уже закрыты: клиент откроет своё.
std::filesystem::path prepareClient(const platform::client::ServerAddress& address) {
    const platform::client::ServerInfo server = DeliveryConnection(address).serverInfo();
    if (server.clientVersion.empty()) {
        throw std::runtime_error("Сервер " + address.host + " (версия " + server.platformVersion +
                                 ") клиентов не раздаёт: он запущен не из поставки. Запускайте "
                                 "platform_client из той же сборки, что и сервер");
    }
    const std::filesystem::path versions = platform::client::userVersionsFolder();
    if (versions.empty()) {
        throw std::runtime_error("Домашний каталог неизвестен, ставить клиента некуда");
    }
    // Новое соединение: до скачивания могли пройти минуты, столько сервер не ждёт.
    std::optional<DeliveryConnection> download;
    const auto readPart = [&](const DeliveryFile& file, std::uint64_t offset) {
        if (!download) {
            download.emplace(address);
        }
        return download->readFilePart(file, offset);
    };
    try {
        return platform::client::installClient(
            versions, server, readPart, [](const std::string& line) { std::cerr << line << '\n'; });
    } catch (const platform::client::ConnectionError& error) {
        throw std::runtime_error(std::string(error.what()) +
                                 ". Клиент скачан не полностью, повторный запуск продолжит");
    }
}

} // namespace

// Из аргументов загрузчику нужен только адрес сервера, остальное он передаёт клиенту: новые команды
// клиента его не меняют (D-140).
int main(int argc, char* argv[]) {
    const platform::client::Terminal terminal;
    try {
        const std::vector<std::string> arguments(argv + 1, argv + argc);
        if (arguments.empty()) {
            std::cout << "Platform loader " << PLATFORM_VERSION << '\n' << kHelp;
            return 0;
        }
        if (arguments.size() < 4) {
            std::cerr << "Неверная команда\n" << kHelp;
            return 1;
        }
        const platform::client::ServerAddress address = platform::client::commandAddress(arguments);
        // Пока клиент работал, сервер могли обновить: тогда клиент просит запустить нужную версию.
        for (;;) {
            const std::filesystem::path folder = prepareClient(address);
            std::cerr.flush();
            const int code =
                platform::client::runProgram(folder / "bin" / PLATFORM_CLIENT_PROGRAM, arguments);
            if (code != platform::client::kRestartCode) {
                return code;
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
