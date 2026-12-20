#pragma once

#include "InfobaseManager.hpp"
#include "Settings.hpp"

#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

namespace platform::server {

// Что нужно команде run сверх списка баз.
struct RunEnvironment {
    Settings settings = {};
    // Возвращает управление, когда сервер пора остановить. main ждёт SIGINT или SIGTERM, тесты
    // проверяют работающий сервер и возвращаются сразу.
    std::function<void()> waitForStop = {};
};

// Выполняет команду администратора и возвращает код завершения процесса: 0 - успех.
// arguments - без имени программы и без --config. Пустой список - реорганизовать все базы и
// завершиться.
int runCommand(const std::vector<std::string>& arguments, InfobaseManager& manager,
               std::ostream& output, std::ostream& errors, const RunEnvironment& environment = {});

} // namespace platform::server
