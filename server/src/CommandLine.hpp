#pragma once

#include "InfobaseManager.hpp"
#include "Settings.hpp"

#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

namespace platform::server {

// Что нужно командам сверх списка баз.
struct RunEnvironment {
    // Не "= {}": на нём GCC 15 выдаёт ложное -Wmaybe-uninitialized.
    Settings settings = Settings();
    // Возвращает управление, когда сервер пора остановить. main ждёт SIGINT или SIGTERM, тесты
    // проверяют работающий сервер и возвращаются сразу.
    std::function<void()> waitForStop = {};
    // Новый пароль для set-password. main читает его из терминала без отображения, тесты задают
    // сами. Пусто - пароль не прочитать. Исключение - текст ошибки для администратора.
    std::function<std::string()> readPassword = {};
};

// Выполняет команду администратора и возвращает код завершения процесса: 0 - успех.
// arguments - без имени программы и без --config. Пустой список - реорганизовать все базы и
// завершиться.
int runCommand(const std::vector<std::string>& arguments, InfobaseManager& manager,
               std::ostream& output, std::ostream& errors, const RunEnvironment& environment = {});

} // namespace platform::server
