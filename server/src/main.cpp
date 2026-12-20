#include "CommandLine.hpp"
#include "InfobaseManager.hpp"
#include "InstalledModules.hpp"
#include "Settings.hpp"
#include <platform/kernel/Version.hpp>
#include <platform/storage/DatabaseServer.hpp>

#include <pthread.h>

#include <csignal>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

// Ждёт SIGINT или SIGTERM. Сигналы блокируются в этом потоке, чтобы их получил sigwait, а не
// обработчик по умолчанию. Других потоков у сервера пока нет; в 3.2 ожидание перейдёт к Asio.
void waitForTerminationSignal() {
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    int received = 0;
    if (pthread_sigmask(SIG_BLOCK, &signals, nullptr) != 0 || sigwait(&signals, &received) != 0) {
        throw std::runtime_error("Не удалось дождаться сигнала остановки");
    }
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        std::vector<std::string> arguments(argv + 1, argv + argc);
        platform::server::Settings settings =
            platform::server::loadSettings(platform::server::takeSettingsFile(arguments));

        if (std::getenv("PLATFORM_POSTGRES") != nullptr) {
            std::cerr << "Переменная PLATFORM_POSTGRES больше не читается: адрес PostgreSQL "
                         "задаётся строкой «postgres = …» в файле настроек\n";
        }
        auto database = platform::storage::DatabaseServer::create(
            platform::storage::DatabaseEngine::PostgreSql, settings.postgres);
        if (arguments.empty()) {
            std::cout << "Platform server " << platform::kernel::version() << '\n'
                      << database->version() << '\n';
        }
        platform::server::InfobaseManager manager(std::move(database),
                                                  platform::server::installedModules());
        return platform::server::runCommand(arguments, manager, std::cout, std::cerr,
                                            {std::move(settings), waitForTerminationSignal});
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
