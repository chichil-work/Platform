#include "Connect.hpp"
#include "Requests.hpp"
#include <platform/client/ServerConnection.hpp>
#include <platform/protocol/MessageChannel.hpp>
#include <platform/protocol/Protocol.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/system/system_error.hpp>

#include <chrono>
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
    : address(std::move(server)), timeout(limit), channel(createChannel(context, tls, address)) {}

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
        throw ConnectionError(describeFailure(address, error, channel.get()));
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
    throwIfRefused(answer);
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
    const tcp::resolver::results_type endpoints = co_await resolveServer(address);
    // Пока искали имя, срок мог выйти впустую: сокет ещё не был открыт.
    channel->expiresAfter(timeout);
    co_await connectChannel(*channel, endpoints);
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
        for (protocol::ChangedRecord& change : readNotify(message.notify())) {
            changes.push_back(std::move(change));
        }
    } else if (message.request() == 0 && message.has_workspace_changed()) {
        // Список открытых форм отдаёт changeForms, следить за ним здесь некому.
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
    return readServerInfo(state_->request(serverInfoRequest()));
}

std::string ServerConnection::readFilePart(const DeliveryFile& file, std::uint64_t offset) {
    return client::readFilePart(state_->request(filePartRequest(file, offset)));
}

OpenedInfobase ServerConnection::openInfobase(const std::string& name, const SchemaOf& schemaOf) {
    // Сервер другой версии может не понять Handshake, а ServerInfo не меняется никогда.
    requireSameVersion(serverInfo());
    return readHandshakeAccepted(state_->request(handshakeRequest(name)), schemaOf);
}

User ServerConnection::login(const std::string& login, const std::string& password) {
    return readUser(state_->request(authRequest(login, password)));
}

std::vector<protocol::FetchResult>
ServerConnection::fetch(const std::vector<protocol::FetchItem>& items) {
    return readFetched(state_->request(fetchRequest(items)), items);
}

std::vector<protocol::SavedRecord>
ServerConnection::commit(const kernel::Commit& commit, const std::vector<kernel::Uuid>& postponed) {
    return readCommitted(state_->request(commitRequest(commit, postponed)), commit);
}

void ServerConnection::subscribe(const std::vector<std::string>& records) {
    readSubscribed(state_->request(subscribeRequest(records)));
}

std::vector<protocol::ChangedRecord>
ServerConnection::waitForChanges(std::chrono::milliseconds timeout) {
    return state_->waitForChanges(timeout);
}

protocol::WorkspaceState ServerConnection::changeForms(const protocol::FormChanges& changes) {
    return readWorkspace(state_->request(changeFormsRequest(changes)));
}

protocol::PostponeResult ServerConnection::postpone(const kernel::Uuid& id,
                                                    const protocol::Draft& draft,
                                                    const std::optional<kernel::Uuid>& replaces) {
    return readPostponeResult(state_->request(postponeRequest(id, draft, replaces)));
}

std::optional<protocol::Draft> ServerConnection::fetchPostponed(const kernel::Uuid& id) {
    return readPostponedDraft(state_->request(fetchPostponedRequest(id)));
}

kernel::ListPage ServerConnection::list(const kernel::ListQuery& query) {
    return readListed(state_->request(listRequest(query)), query.fields.size(), query.limit);
}

protocol::Catalog ServerConnection::fetchCatalog() {
    return readCatalog(state_->request(fetchCatalogRequest()));
}

std::vector<kernel::Value>
ServerConnection::fetchPresentations(const std::vector<protocol::RecordRef>& records) {
    return readPresentations(state_->request(presentationsRequest(records)), records.size());
}

protocol::History ServerConnection::fetchHistory(const protocol::HistoryQuery& query) {
    return readHistory(state_->request(historyRequest(query)));
}

std::optional<kernel::RecordSnapshot> ServerConnection::fetchVersion(const std::string& record,
                                                                     const kernel::Uuid& id,
                                                                     std::int64_t version) {
    return readRecordVersion(state_->request(versionRequest(record, id, version)), record, id);
}

void ServerConnection::ping() {
    readPong(state_->request(pingRequest()));
}

} // namespace platform::client
