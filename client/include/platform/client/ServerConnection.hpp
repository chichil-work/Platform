#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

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
};

// Соединение с сервером (D-070). Каждый вызов ждёт ответа, вызывать из одного потока.
// Бросает ConnectionError, ServerError, а на непонятный ответ - protocol::ProtocolError.
// Уведомления читаются, пока идёт любой вызов, и копятся до waitForChanges.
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
    // Вход после openInfobase (D-065), один раз на соединение. Неверный логин или пароль -
    // ServerError с кодом AuthFailed; после него сервер отвечает с растущей задержкой. До входа у
    // соединения 10 секунд с подключения, поэтому пароль нужно спросить до него.
    User login(const std::string& login, const std::string& password);
    // Записи по id после входа, результаты в порядке items. Не больше protocol::kMaxFetchItems
    // записей; если ответ не помещается в сообщение - ServerError с кодом ResponseTooLarge.
    std::vector<protocol::FetchResult> fetch(const std::vector<protocol::FetchItem>& items);
    // Сохраняет пакет от имени вошедшего пользователя: все записи или ни одной. Результаты в
    // порядке пакета, их принимает Record::acceptChanges. id пакета создаёт вызывающий. Если
    // после отправки пришёл ConnectionError, тот же пакет с тем же id повторяют в новом
    // соединении: сервер узнаёт его и отвечает прежним результатом. Не больше
    // protocol::kMaxCommitChanges записей.
    //   CommitConflict, CommitInvalid; ServerError с кодом MissingReference - ссылка на запись,
    //   которой нет.
    std::vector<protocol::SavedRecord> commit(const kernel::Commit& commit);
    // Подписывается на изменения records (D-085), заменяя прежний набор; пустой список -
    // отписаться от всего. Только после входа. Неизвестный Record - ServerError с кодом
    // BadRequest, набор прежний. Чтобы не пропустить изменение, сначала subscribe, потом fetch.
    void subscribe(const std::vector<std::string>& records);
    // Записи, которые после прошлого вызова сохранили другие. Если таких нет, ждёт первого
    // уведомления не дольше timeout; пустой список - срок вышел, соединение остаётся рабочим.
    // Версия не новее известной - не новость. Пятиминутный срок сервера ожидание не продлевает:
    // это делает ping, и это забота вызывающего.
    std::vector<protocol::ChangedRecord> waitForChanges(std::chrono::milliseconds timeout);
    // Сервер закрывает соединение после 5 минут без сообщений, ping его продлевает.
    void ping();

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace platform::client
