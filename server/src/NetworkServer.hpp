#pragma once

#include "InfobaseManager.hpp"
#include "InfobaseRegistry.hpp"
#include "Settings.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>

namespace platform::server {

// Сеть не запустить: неверный адрес, занятый порт, не читается сертификат.
class NetworkError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Сроки соединения (D-063, D-087).
struct NetworkTimeouts {
    // От подключения до входа пользователя, вместе с рукопожатием TLS и Handshake.
    std::chrono::milliseconds handshake = std::chrono::seconds(10);
    // Без сообщений после входа.
    std::chrono::milliseconds idle = std::chrono::minutes(60);
    // Задержка после первого неверного пароля, дальше она удваивается (D-065).
    std::chrono::milliseconds loginDelay = std::chrono::seconds(1);
    // Перерыв между проверками блокировок таблиц и списка баз (D-082).
    std::chrono::milliseconds connectionCheck = std::chrono::seconds(30);
    // На отправку ответа до входа и последнего ответа перед закрытием соединения: клиент может его
    // не читать.
    std::chrono::milliseconds reply = std::chrono::seconds(10);
};

// Принимает клиентов по TCP + TLS. Соединения обслуживает один поток. Запросы к базе идут в её
// рабочих потоках, открытие закрытой базы и проверка пароля - в общих (D-083).
class NetworkServer {
public:
    // Строка в вывод сервера. Вызывается из разных потоков.
    using Log = std::function<void(const std::string&)>;

    // Занимает адрес и читает сертификат: NetworkError. registry и configuration должны жить
    // дольше.
    NetworkServer(const NetworkSettings& settings, InfobaseRegistry& registry,
                  const Configuration& configuration, Log log, NetworkTimeouts timeouts = {});
    NetworkServer(const NetworkServer&) = delete;
    NetworkServer& operator=(const NetworkServer&) = delete;
    // Останавливает, если не остановлен.
    ~NetworkServer();

    // "0.0.0.0:7430". Если в настройках порт 0, порт здесь настоящий.
    std::string address() const;
    std::uint16_t port() const;

    // Вызывать один раз. Потоки сервера не получают SIGINT и SIGTERM: их ждёт main.
    void start();
    // Новых клиентов не принимает, дожидается ответов на начатые запросы и закрывает соединения.
    void stop();

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace platform::server
