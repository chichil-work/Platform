#pragma once

#include "Delivery.hpp"
#include "InfobaseManager.hpp"
#include "InstalledModules.hpp"
#include "Settings.hpp"

#include <chrono>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace platform::server {

// Как run отделяется от терминала (D-113).
struct Background {
    // Файл, в который после detach идёт вывод сервера.
    std::string log;
    // Вызывается один раз, когда сервер уже принимает клиентов.
    std::function<void()> detach;
};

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
    // Сколько stop ждёт завершения сервера.
    std::chrono::milliseconds stopTimeout = std::chrono::seconds(30);
    // Пусто - run работает в терминале.
    std::optional<Background> background = std::nullopt;
    // Поставка, из которой запущен сервер. nullptr - run раздаёт только номер версии.
    std::shared_ptr<const Delivery> delivery = nullptr;
};

// Выполняет команду администратора и возвращает код завершения процесса: 0 - успех.
// arguments - без имени программы и без --config. Пустой список - реорганизовать все базы и
// завершиться.
int runCommand(const std::vector<std::string>& arguments, InfobaseManager& manager,
               std::ostream& output, std::ostream& errors, const RunEnvironment& environment = {});

// Команда check-modules (D-088): какие модули сервер загрузит, а какие нет и почему. PostgreSQL ей
// не нужен. Возвращает код завершения: 0 - годны все.
int checkModules(const InstalledModules& installed, std::ostream& output);
// Команда check-delivery (D-139): цела ли поставка и какие клиенты в ней есть. PostgreSQL ей не
// нужен. Возвращает код завершения: 0 - цела, и клиенты получат все модули сервера.
int checkDelivery(const Delivery& delivery, std::ostream& output);
// Только негодные модули: предупреждение перед остальными командами.
void printModuleProblems(const InstalledModules& installed, std::ostream& errors);

} // namespace platform::server
