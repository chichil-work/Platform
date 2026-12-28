#pragma once

#include <platform/kernel/Record.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <cstdint>
#include <functional>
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

// Собирает схему из модулей базы: имена - от сервера, зависимости раньше зависящих. Какого-то из
// них у клиента нет - ServerError с кодом SchemaMismatch. Зовётся и из сетевого потока.
using SchemaOf = std::function<kernel::Schema(const std::vector<std::string>& modules)>;

// Открытая сервером база.
struct OpenedInfobase {
    // Номер открытия: другой значит, что базу за это время закрывали, и прежняя версия записи
    // может означать другие данные (D-093).
    kernel::Uuid opening;
    // Схема модулей этой базы (D-116), та же, что у сервера.
    kernel::Schema schema;
    std::string fingerprint;
};

// Нет связи: сервер недоступен, сертификат не принят, ответ не пришёл в срок. Соединение закрыто.
class ConnectionError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Сервер ответил отказом или клиент ему не подходит: другая версия, другие модули. Соединение
// остаётся открытым.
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

// Файл клиента в поставке сервера.
struct DeliveryFile {
    // От каталога, в котором лежит bin клиента, через "/".
    std::string path;
    std::uint64_t size = 0;
    // 32 байта.
    std::string sha256;
};

struct ServerInfo {
    std::string platformVersion;
    // Версия клиента под эту ОС в поставке сервера, например "1.4.2-3fa9c12e" (D-139). Пусто -
    // сервер клиентов не раздаёт.
    std::string clientVersion = {};
    // Из каких файлов этот клиент состоит.
    std::vector<DeliveryFile> files = {};
};

// Пользователь, который вошёл.
struct User {
    kernel::Uuid id;
    std::string name;
    // Ключ черновиков, 32 байта (D-092). На диск не пишется и никому не показывается.
    std::string draftKey;
};

} // namespace platform::client
