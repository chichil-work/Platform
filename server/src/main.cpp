#include "BackgroundRun.hpp"
#include "CommandLine.hpp"
#include "ConfiguredModules.hpp"
#include "InfobaseManager.hpp"
#include "InstalledModules.hpp"
#include "Settings.hpp"
#include <platform/kernel/Version.hpp>
#include <platform/storage/DatabaseServer.hpp>

#include <pthread.h>
#include <termios.h>
#include <unistd.h>

#include <csignal>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

// Блокирует в этом потоке SIGINT и SIGTERM, чтобы их получил sigwait, а не обработчик по умолчанию.
// Потоки сети блокируют их у себя сами, см. NetworkServer::start.
sigset_t blockStopSignals() {
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    if (pthread_sigmask(SIG_BLOCK, &signals, nullptr) != 0) {
        throw std::runtime_error("Не удалось подготовиться к сигналу остановки");
    }
    return signals;
}

void waitForTerminationSignal() {
    const sigset_t signals = blockStopSignals();
    int received = 0;
    if (sigwait(&signals, &received) != 0) {
        throw std::runtime_error("Не удалось дождаться сигнала остановки");
    }
}

// Одна строка из терминала без отображения. Не терминал (файл, канал) - строка как есть.
std::string readLine(const char* prompt, bool hidden) {
    termios previous{};
    if (hidden) {
        std::cerr << prompt << std::flush;
        tcgetattr(STDIN_FILENO, &previous);
        termios silent = previous;
        silent.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        tcsetattr(STDIN_FILENO, TCSANOW, &silent);
    }
    std::string line;
    const bool read = static_cast<bool>(std::getline(std::cin, line));
    if (hidden) {
        tcsetattr(STDIN_FILENO, TCSANOW, &previous);
        std::cerr << '\n';
    }
    if (!read) {
        throw std::runtime_error("Пароль не введён");
    }
    return line;
}

// Пароль не берётся из аргументов: их видно в ps и в истории команд.
std::string readPassword() {
    if (isatty(STDIN_FILENO) == 0) {
        return readLine("", false);
    }
    std::string password = readLine("Новый пароль: ", true);
    if (readLine("Повторите пароль: ", true) != password) {
        throw std::runtime_error("Пароли не совпадают, пароль не изменён");
    }
    return password;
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
        platform::server::InstalledModules installed = platform::server::loadInstalledModules(
            settings.modulesDir.empty() ? platform::passport::defaultModulesFolder()
                                        : std::filesystem::path(settings.modulesDir));
        // Без PostgreSQL: каталог проверяют и там, где базы ещё нет.
        if (arguments == std::vector<std::string>{"check-modules"}) {
            return platform::server::checkModules(installed, std::cout);
        }
        platform::server::printModuleProblems(installed, std::cerr);
        auto database = platform::storage::DatabaseServer::create(
            platform::storage::DatabaseEngine::PostgreSql, settings.postgres);
        if (arguments.empty()) {
            std::cout << "Platform server " << platform::kernel::version() << '\n'
                      << database->version() << '\n';
        }
        platform::server::InfobaseManager manager(
            std::move(database),
            std::make_unique<platform::server::ConfiguredModules>(
                platform::server::infobasesFolder(settings), std::move(installed)));
        const std::string configuredLog = settings.log;
        platform::server::RunEnvironment environment{.settings = std::move(settings),
                                                     .waitForStop = waitForTerminationSignal,
                                                     .readPassword = readPassword};
        const auto execute = [&] {
            return platform::server::runCommand(arguments, manager, std::cout, std::cerr,
                                                environment);
        };
        if (arguments != std::vector<std::string>{"run"}) {
            return execute();
        }
        const std::filesystem::path log = platform::server::logPath(configuredLog);
        return platform::server::runInBackground(log, [&](const std::function<void()>& detach) {
            environment.background = {log.string(), [&detach] {
                                          // Сигнал может прийти сразу после detach.
                                          blockStopSignals();
                                          detach();
                                      }};
            return execute();
        });
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
