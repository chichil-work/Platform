#pragma once

#include <platform/kernel/Schema.hpp>
#include <platform/protocol/Protocol.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>

namespace platform::client {

struct ServerAddress {
    // Имя или IP-адрес. Должен быть в сертификате сервера.
    std::string host;
    std::uint16_t port = protocol::kDefaultPort;
    // Файл PEM с сертификатами, которым клиент доверяет (D-063).
    std::string trustedCertificates;
};

// Нет связи: сервер недоступен, сертификат не принят, ответ не пришёл в срок. Соединение закрыто.
class ConnectionError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Сервер ответил отказом. Соединение остаётся открытым.
class ServerError : public std::runtime_error {
public:
    ServerError(protocol::ErrorCode code, const std::string& message)
        : std::runtime_error(message), code_(code) {}

    protocol::ErrorCode code() const noexcept { return code_; }

private:
    protocol::ErrorCode code_;
};

struct ServerInfo {
    std::string platformVersion;
};

// Соединение с сервером (D-070). Каждый вызов ждёт ответа, вызывать из одного потока.
// Бросает ConnectionError, ServerError, а на непонятный ответ - protocol::ProtocolError.
class ServerConnection {
public:
    // Подключается и проверяет сертификат. timeout - срок каждого запроса и подключения.
    explicit ServerConnection(const ServerAddress& address,
                              std::chrono::milliseconds timeout = std::chrono::seconds(30));
    ServerConnection(const ServerConnection&) = delete;
    ServerConnection& operator=(const ServerConnection&) = delete;
    ~ServerConnection();

    // Можно до Handshake.
    ServerInfo serverInfo();
    // Сверяет версии и схемы и выбирает информационную базу, один раз на соединение. Клиент другой
    // версии не работает: ServerError с кодом VersionMismatch (D-071).
    void openInfobase(const std::string& name, const kernel::Schema& schema);
    // Сервер закрывает соединение после 5 минут без сообщений, ping его продлевает.
    void ping();

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace platform::client
