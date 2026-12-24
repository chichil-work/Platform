#pragma once

#include <platform/kernel/Record.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

// Общее для ServerConnection и AsyncConnection.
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

// Пакет не сохранён: запись уже другой версии. Соединение остаётся открытым.
class CommitConflict : public ServerError {
public:
    CommitConflict(std::string record, const kernel::Uuid& id, std::int64_t expected,
                   std::int64_t actual);

    const std::string& record() const noexcept { return record_; }
    const kernel::Uuid& id() const noexcept { return id_; }
    // Версия, от которой сделаны изменения.
    std::int64_t expected() const noexcept { return expected_; }
    // Версия в базе, 0 - записи нет.
    std::int64_t actual() const noexcept { return actual_; }

private:
    std::string record_;
    kernel::Uuid id_;
    std::int64_t expected_;
    std::int64_t actual_;
};

// Пакет не сохранён: ошибки проверки одной записи. Соединение остаётся открытым.
class CommitInvalid : public ServerError {
public:
    CommitInvalid(std::string record, const kernel::Uuid& id,
                  std::vector<kernel::ValidationError> errors);

    const std::string& record() const noexcept { return record_; }
    const kernel::Uuid& id() const noexcept { return id_; }
    const std::vector<kernel::ValidationError>& errors() const noexcept { return errors_; }

private:
    std::string record_;
    kernel::Uuid id_;
    std::vector<kernel::ValidationError> errors_;
};

struct ServerInfo {
    std::string platformVersion;
};

// Пользователь, который вошёл.
struct User {
    kernel::Uuid id;
    std::string name;
    // Ключ черновиков, 32 байта (D-092). На диск не пишется и никому не показывается.
    std::string draftKey;
};

} // namespace platform::client
