#pragma once

#include <platform/kernel/DateTime.hpp>

#include <chrono>
#include <optional>
#include <string>

namespace platform::server {

// Процесс platform_server run. Его номер и машину видно в имени подключения, которым он держит
// список баз (InfobaseManager::lockServer): по нему процесс находит команда stop (D-113).
struct ServerProcess {
    int id = 0; // 0 - неизвестен: сервер прежней версии, или СУБД скрыла имя подключения
    std::string host;
    // Версия поставки. Пусто - сборка разработчика, или не поместилась в имя подключения.
    std::string delivery = {};
    bool local = false; // работает на этой машине
    // Когда занял список баз: при запуске или после потери связи с PostgreSQL.
    std::optional<kernel::DateTime> since = std::nullopt;
};

// Имя подключения для этого процесса. delivery - версия поставки или пусто.
std::string processConnectionName(const std::string& delivery = {});
ServerProcess parseConnectionName(const std::string& name);

// Файл, в который процесс этой машины пишет вывод. Пусто - пишет не в файл, или его не узнать.
std::string outputFile(int id);

// Просит процесс остановиться (SIGTERM), force - завершает его сразу (SIGKILL). Ждёт завершения не
// дольше timeout: false - процесс ещё работает. std::runtime_error, если такого процесса нет, это
// не сервер или на него нет прав.
bool stopProcess(int id, bool force, std::chrono::milliseconds timeout);

} // namespace platform::server
