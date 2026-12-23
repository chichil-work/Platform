#include <platform/client/ServerConnection.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/protocol/MessageChannel.hpp>
#include <platform/protocol/RecordCodec.hpp>
#include <platform/protocol/RecordMessages.hpp>
#include <platform/protocol/UuidBytes.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
#include <boost/asio/ssl/verify_mode.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/system/error_code.hpp>
#include <boost/system/system_error.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace platform::client {

namespace asio = boost::asio;
namespace v1 = protocol::v1;

using tcp = asio::ip::tcp;

namespace {

kernel::Uuid readUuid(const std::string& bytes) {
    const std::optional<kernel::Uuid> id = protocol::uuidFromBytes(bytes);
    if (!id) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
    return *id;
}

} // namespace

// context крутится только внутри вызовов. Одно чтение всегда начато и между вызовами ждёт:
// отменить его значило бы оборвать поток TLS на середине кадра.
struct ServerConnection::State {
    State(ServerAddress server, std::chrono::milliseconds limit);
    State(const State&) = delete;
    State& operator=(const State&) = delete;
    // Дожидается конца начатого чтения, пока всё, чем оно пользуется, ещё есть.
    ~State();

    // Подключается и начинает читать.
    void open();
    // Отправляет запрос и ждёт ответа на него. Отказ сервера - ServerError.
    v1::Envelope request(v1::Envelope message);
    std::vector<protocol::ChangedRecord> waitForChanges(std::chrono::milliseconds limit);

    asio::awaitable<void> connect();
    asio::awaitable<void> send(const v1::Envelope& message);
    // Читает, пока соединение живо.
    asio::awaitable<void> receive();
    // Notify - в очередь, ответ - тому, кто его ждёт.
    void accept(v1::Envelope message);
    // Запоминает первую ошибку чтения или записи.
    void remember(std::exception_ptr error);
    template <typename Done> void runUntil(Done done);
    // Бросает, если соединение уже не работает.
    void check();
    void close() noexcept;
    // Закрывает соединение и бросает причину - ту, что запомнена.
    [[noreturn]] void disconnect();

    ServerAddress address;
    std::chrono::milliseconds timeout;
    asio::io_context context{1};
    asio::ssl::context tls{asio::ssl::context::tls_client};
    std::unique_ptr<protocol::MessageChannel> channel;
    std::uint64_t lastRequest = 0;
    // Номер запроса, ответа на который ждут, 0 - никакого.
    std::uint64_t awaited = 0;
    std::optional<v1::Envelope> response;
    std::vector<protocol::ChangedRecord> changes;
    std::exception_ptr failure;
    bool closed = false;
};

ServerConnection::State::State(ServerAddress server, std::chrono::milliseconds limit)
    : address(std::move(server)), timeout(limit) {
    protocol::requireModernTls(tls);
    boost::system::error_code error;
    tls.load_verify_file(address.trustedCertificates, error);
    if (error) {
        throw ConnectionError("Не удалось прочитать доверенные сертификаты " +
                              address.trustedCertificates + ": " + error.message());
    }
    channel = std::make_unique<protocol::MessageChannel>(tcp::socket(context), tls);
    channel->stream().set_verify_mode(asio::ssl::verify_peer);
    channel->stream().set_verify_callback(asio::ssl::host_name_verification(address.host));
}

ServerConnection::State::~State() {
    close();
}

void ServerConnection::State::remember(std::exception_ptr error) {
    if (error && !failure) {
        failure = std::move(error);
    }
}

// Пока done не вернёт true, должна идти операция, которая этого добьётся.
template <typename Done> void ServerConnection::State::runUntil(Done done) {
    context.restart();
    while (!done()) {
        context.run_one();
    }
}

void ServerConnection::State::check() {
    if (closed) {
        throw ConnectionError("Соединение с сервером закрыто");
    }
    if (failure) {
        disconnect();
    }
}

void ServerConnection::State::close() noexcept {
    closed = true;
    if (!channel) {
        return;
    }
    try {
        channel->cancelDeadline();
        channel->close();
        context.restart();
        context.run();
    } catch (const std::exception&) {
        // Соединение всё равно больше не нужно.
    }
}

void ServerConnection::State::disconnect() {
    close();
    try {
        std::rethrow_exception(failure);
    } catch (const boost::system::system_error& error) {
        const std::string server = address.host + ":" + std::to_string(address.port);
        if (channel->expired()) {
            throw ConnectionError("Сервер " + server + " не ответил вовремя");
        }
        throw ConnectionError("Нет связи с сервером " + server + ": " + error.code().message());
    }
}

void ServerConnection::State::open() {
    bool connected = false;
    channel->expiresAfter(timeout);
    asio::co_spawn(context, connect(), [this, &connected](std::exception_ptr error) {
        connected = true;
        remember(std::move(error));
    });
    runUntil([&connected] { return connected; });
    channel->cancelDeadline();
    if (failure) {
        disconnect();
    }
    asio::co_spawn(context, receive(), [this](std::exception_ptr error) {
        remember(std::move(error));
        channel->close();
    });
}

v1::Envelope ServerConnection::State::request(v1::Envelope message) {
    check();
    message.set_request(++lastRequest);
    awaited = lastRequest;
    response.reset();
    bool sent = false;
    // Срок всего запроса, вместе с отправкой. Вышел - соединение закрывается.
    channel->expiresAfter(timeout);
    asio::co_spawn(context, send(message), [this, &sent](std::exception_ptr error) {
        sent = true;
        remember(std::move(error));
    });
    runUntil([this, &sent] { return sent && (response || failure); });
    channel->cancelDeadline();
    awaited = 0;
    if (!response) {
        disconnect();
    }
    v1::Envelope answer = std::move(*response);
    response.reset();
    if (answer.has_error()) {
        throw ServerError(static_cast<protocol::ErrorCode>(answer.error().code()),
                          answer.error().message());
    }
    return answer;
}

std::vector<protocol::ChangedRecord>
ServerConnection::State::waitForChanges(std::chrono::milliseconds limit) {
    // Накопленное отдаётся и после обрыва: о нём скажет следующий вызов.
    if (changes.empty()) {
        check();
    }
    context.restart();
    // Сначала то, что уже пришло.
    context.poll();
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (changes.empty() && !failure && std::chrono::steady_clock::now() < deadline) {
        context.run_one_until(deadline);
    }
    if (changes.empty() && failure) {
        disconnect();
    }
    return std::exchange(changes, {});
}

asio::awaitable<void> ServerConnection::State::connect() {
    tcp::resolver resolver(context);
    const std::string port = std::to_string(address.port);
    const tcp::resolver::results_type endpoints =
        co_await resolver.async_resolve(address.host, port, asio::use_awaitable);
    // Пока искали имя, срок мог выйти впустую: сокет ещё не был открыт.
    channel->expiresAfter(timeout);
    co_await asio::async_connect(channel->stream().lowest_layer(), endpoints, asio::use_awaitable);
    channel->stream().lowest_layer().set_option(tcp::no_delay(true));
    co_await channel->stream().async_handshake(asio::ssl::stream_base::client, asio::use_awaitable);
}

asio::awaitable<void> ServerConnection::State::send(const v1::Envelope& message) {
    co_await channel->write(message);
}

asio::awaitable<void> ServerConnection::State::receive() {
    for (;;) {
        accept(co_await channel->read(protocol::kMaxMessageBytes));
    }
}

void ServerConnection::State::accept(v1::Envelope message) {
    if (message.request() == 0 && message.has_notify()) {
        for (const v1::ChangedRecord& record : message.notify().records()) {
            changes.push_back({record.record(), readUuid(record.id()), record.version()});
        }
    } else if (message.request() != 0 && message.request() == awaited && !response) {
        response = std::move(message);
    } else {
        throw protocol::ProtocolError("Сервер ответил не на тот запрос");
    }
}

ServerConnection::ServerConnection(const ServerAddress& address, std::chrono::milliseconds timeout)
    : state_(std::make_unique<State>(address, timeout)) {
    state_->open();
}

ServerConnection::~ServerConnection() = default;

ServerInfo ServerConnection::serverInfo() {
    v1::Envelope message;
    message.mutable_server_info_request();
    const v1::Envelope reply = state_->request(std::move(message));
    if (!reply.has_server_info()) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
    return {reply.server_info().platform_version()};
}

void ServerConnection::openInfobase(const std::string& name, const kernel::Schema& schema) {
    // Сервер другой версии может не понять Handshake, а ServerInfo не меняется никогда.
    const std::string version(kernel::version());
    const ServerInfo info = serverInfo();
    if (info.platformVersion != version) {
        throw ServerError(protocol::ErrorCode::VersionMismatch,
                          "Версия клиента " + version + ", а сервера " + info.platformVersion +
                              ": нужен клиент той же версии");
    }
    v1::Envelope message;
    v1::Handshake& handshake = *message.mutable_handshake();
    handshake.set_protocol_version(protocol::kProtocolVersion);
    handshake.set_platform_version(version);
    handshake.set_infobase(name);
    handshake.set_schema_fingerprint(protocol::schemaFingerprint(schema));
    if (!state_->request(std::move(message)).has_handshake_accepted()) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
}

User ServerConnection::login(const std::string& login, const std::string& password) {
    v1::Envelope message;
    v1::Auth& auth = *message.mutable_auth();
    auth.set_login(login);
    auth.set_password(password);
    const v1::Envelope reply = state_->request(std::move(message));
    if (!reply.has_auth_accepted()) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
    return {readUuid(reply.auth_accepted().user_id()), reply.auth_accepted().user_name()};
}

CommitConflict::CommitConflict(std::string record, const kernel::Uuid& id, std::int64_t expected,
                               std::int64_t actual)
    : ServerError(protocol::ErrorCode::Conflict,
                  "Запись уже изменил другой пользователь, обновите её и повторите"),
      record_(std::move(record)), id_(id), expected_(expected), actual_(actual) {}

CommitInvalid::CommitInvalid(std::string record, const kernel::Uuid& id,
                             std::vector<kernel::ValidationError> errors)
    : ServerError(protocol::ErrorCode::ValidationFailed,
                  errors.empty() ? "Запись не прошла проверку" : errors.front().message),
      record_(std::move(record)), id_(id), errors_(std::move(errors)) {}

std::vector<protocol::FetchResult>
ServerConnection::fetch(const std::vector<protocol::FetchItem>& items) {
    v1::Envelope message;
    v1::Fetch& request = *message.mutable_fetch();
    for (const protocol::FetchItem& item : items) {
        v1::FetchItem& itemMessage = *request.add_items();
        itemMessage.set_record(item.record);
        itemMessage.set_id(protocol::uuidToBytes(item.id));
        itemMessage.set_known_version(item.knownVersion);
    }
    const v1::Envelope reply = state_->request(std::move(message));
    if (!reply.has_fetched() ||
        static_cast<std::size_t>(reply.fetched().results_size()) != items.size()) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
    std::vector<protocol::FetchResult> results;
    results.reserve(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        const v1::FetchResult& result = reply.fetched().results(static_cast<int>(i));
        switch (result.result_case()) {
        case v1::FetchResult::kUpToDate:
            results.push_back({protocol::FetchStatus::UpToDate});
            break;
        case v1::FetchResult::kMissing:
            results.push_back({protocol::FetchStatus::Missing});
            break;
        case v1::FetchResult::kSnapshot: {
            kernel::RecordSnapshot snapshot = protocol::fromMessage(result.snapshot());
            if (snapshot.record != items[i].record || snapshot.id != items[i].id) {
                throw protocol::ProtocolError("Сервер прислал не ту запись");
            }
            results.push_back({protocol::FetchStatus::Changed, std::move(snapshot)});
            break;
        }
        case v1::FetchResult::RESULT_NOT_SET:
            throw protocol::ProtocolError("Сервер прислал не то, что просили");
        }
    }
    return results;
}

std::vector<protocol::SavedRecord> ServerConnection::commit(const kernel::Commit& commit) {
    v1::Envelope message;
    v1::Commit& request = *message.mutable_commit();
    request.set_id(protocol::uuidToBytes(commit.id));
    for (const kernel::ChangeSet& changes : commit.changes) {
        protocol::toMessage(changes, *request.add_changes());
    }
    const v1::Envelope reply = state_->request(std::move(message));
    if (reply.has_commit_rejected()) {
        const v1::CommitRejected& rejected = reply.commit_rejected();
        if (rejected.has_conflict()) {
            const v1::VersionConflict& conflict = rejected.conflict();
            throw CommitConflict(conflict.record(), readUuid(conflict.id()),
                                 conflict.expected_version(), conflict.actual_version());
        }
        if (rejected.has_validation()) {
            const v1::ValidationFailure& validation = rejected.validation();
            std::vector<kernel::ValidationError> errors;
            for (const v1::FieldError& error : validation.errors()) {
                errors.push_back({error.path(), error.message()});
            }
            throw CommitInvalid(validation.record(), readUuid(validation.id()), std::move(errors));
        }
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
    if (!reply.has_committed() ||
        static_cast<std::size_t>(reply.committed().records_size()) != commit.changes.size()) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
    std::vector<protocol::SavedRecord> saved;
    saved.reserve(commit.changes.size());
    for (const v1::SavedRecord& record : reply.committed().records()) {
        protocol::SavedRecord item{record.version()};
        if (record.changed()) {
            const kernel::DateTime time(
                kernel::DateTime::TimePoint{std::chrono::microseconds{record.updated_at()}});
            item.stamp = kernel::SaveStamp{record.version(), readUuid(record.updated_by()), time};
        }
        saved.push_back(std::move(item));
    }
    return saved;
}

void ServerConnection::subscribe(const std::vector<std::string>& records) {
    v1::Envelope message;
    // И пустой список - Subscribe: им отписываются.
    v1::Subscribe& request = *message.mutable_subscribe();
    for (const std::string& record : records) {
        request.add_records(record);
    }
    if (!state_->request(std::move(message)).has_subscribed()) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
}

std::vector<protocol::ChangedRecord>
ServerConnection::waitForChanges(std::chrono::milliseconds timeout) {
    return state_->waitForChanges(timeout);
}

void ServerConnection::ping() {
    v1::Envelope message;
    message.mutable_ping();
    if (!state_->request(std::move(message)).has_pong()) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
}

} // namespace platform::client
