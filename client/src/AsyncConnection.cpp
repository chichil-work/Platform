#include "Connect.hpp"
#include "Requests.hpp"
#include <platform/client/AsyncConnection.hpp>
#include <platform/protocol/MessageChannel.hpp>
#include <platform/protocol/Protocol.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/system/error_code.hpp>

#include <atomic>
#include <cstddef>
#include <deque>
#include <thread>
#include <type_traits>

namespace platform::client {

namespace asio = boost::asio;
namespace v1 = protocol::v1;

using boost::system::error_code;
using tcp = asio::ip::tcp;

namespace {

// Номер запроса внутри сообщения: его добавляют после проверки размера.
constexpr std::size_t kMaxRequestNumberBytes = 11;

// Принимает ответ или причину, по которой его не будет. Бросает ProtocolError, если ответ
// непонятен; тогда его зовут ещё раз, уже с причиной.
using Finish = std::function<void(const v1::Envelope* reply, std::exception_ptr failure)>;

// Исключение отдаётся другому потоку целиком: здесь ссылок на него не остаётся.
template <typename T, typename Read> Result<T> readReply(const v1::Envelope& reply, Read& read) {
    std::exception_ptr refusal;
    try {
        throwIfRefused(reply);
        if constexpr (std::is_void_v<T>) {
            read(reply);
            return Result<void>();
        } else {
            return Result<T>(read(reply));
        }
    } catch (const ServerError&) {
        refusal = std::current_exception();
    }
    return Result<T>(std::move(refusal));
}

} // namespace

// Поток вызывающего трогает только alive, счётчики и context, остальное - сетевой поток.
struct AsyncConnection::State {
    struct Pending {
        std::uint64_t number;
        std::chrono::milliseconds timeout;
        Finish finish;
    };

    State(ServerAddress server, Executor caller, ConnectionEvents handlers,
          ConnectionTimeouts limits);
    State(const State&) = delete;
    State& operator=(const State&) = delete;
    ~State();

    // Из потока вызывающего: проверяет размер и передаёт запрос сетевому потоку.
    void send(v1::Envelope message, Finish finish);
    // Разбирает ответ функцией read и отдаёт результат в done.
    template <typename T, typename Read> Finish finishWith(Read read, Callback<T> done);

    // Подключается, читает, пока соединение живо, и сообщает о его конце.
    asio::awaitable<void> run();
    void start(v1::Envelope message, std::chrono::milliseconds timeout, Finish finish);
    void accept(const v1::Envelope& message);
    void startWriter();
    asio::awaitable<void> writeQueued();
    // Есть запросы без ответа - срок первого из них, нет - ожидание перед Ping.
    void updateDeadline();
    void ping();
    // Закрывает канал, остальное сделает run. Причина остаётся первая.
    void fail(const std::string& text);
    // Соединения больше нет: отказы на все запросы и событие closed.
    void conclude();
    void refusePending();
    std::string describe(const std::exception& error) const;
    void countTraffic() noexcept;
    // Передаёт action потоку вызывающего.
    void deliver(std::function<void()> action);

    const ServerAddress address;
    const Executor executor;
    // Общие с задачами: событие может уничтожить соединение.
    const std::shared_ptr<const ConnectionEvents> events;
    const ConnectionTimeouts timeouts;
    // Меняется и читается только в потоке вызывающего.
    const std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::atomic<std::uint64_t> sent{0};
    std::atomic<std::uint64_t> received{0};

    asio::io_context context{1};
    asio::executor_work_guard<asio::io_context::executor_type> guard{context.get_executor()};
    asio::ssl::context tls{asio::ssl::context::tls_client};
    std::unique_ptr<protocol::MessageChannel> channel;
    // Пауза перед подключением, а потом - ожидание перед Ping.
    asio::steady_timer silence{context};
    std::uint64_t lastRequest = 0;
    // Запросы без ответа, в том числе ещё не отправленные. Сервер отвечает по порядку.
    std::deque<Pending> pending;
    std::deque<v1::Envelope> outgoing;
    bool connected = false;
    bool writing = false;
    bool closed = false;
    // Объект уничтожают: сообщать некому.
    bool stopping = false;
    std::string reason;

    std::thread thread;
};

AsyncConnection::State::State(ServerAddress server, Executor caller, ConnectionEvents handlers,
                              ConnectionTimeouts limits)
    : address(std::move(server)), executor(std::move(caller)),
      events(std::make_shared<const ConnectionEvents>(std::move(handlers))), timeouts(limits) {
    asio::co_spawn(context, run(), asio::detached);
    thread = std::thread([this] { context.run(); });
}

AsyncConnection::State::~State() {
    *alive = false;
    asio::post(context, [this] {
        stopping = true;
        fail("Соединение закрыто");
    });
    guard.reset();
    // Callback без ответа уничтожаются уже здесь, в потоке вызывающего.
    thread.join();
}

void AsyncConnection::State::send(v1::Envelope message, Finish finish) {
    const std::size_t size = message.ByteSizeLong();
    if (size + kMaxRequestNumberBytes > protocol::kMaxMessageBytes) {
        throw protocol::ProtocolError("Сообщение слишком большое: " + std::to_string(size) +
                                      " байт");
    }
    asio::post(context, [this, message = std::move(message), finish = std::move(finish)]() mutable {
        start(std::move(message), timeouts.request, std::move(finish));
    });
}

template <typename T, typename Read>
Finish AsyncConnection::State::finishWith(Read read, Callback<T> done) {
    return [this, read = std::move(read),
            done = std::move(done)](const v1::Envelope* reply, std::exception_ptr failure) mutable {
        Result<T> result =
            reply != nullptr ? readReply<T>(*reply, read) : Result<T>(std::move(failure));
        deliver([done = std::move(done), result = std::move(result)]() mutable {
            done(std::move(result));
        });
    };
}

asio::awaitable<void> AsyncConnection::State::run() {
    try {
        if (timeouts.pause.count() > 0) {
            silence.expires_after(timeouts.pause);
            // Объект уничтожают - ожидание прервано исключением.
            co_await silence.async_wait(asio::use_awaitable);
        }
        channel = createChannel(context, tls, address);
        const tcp::resolver::results_type endpoints = co_await resolveServer(address);
        if (!stopping) {
            channel->expiresAfter(timeouts.request);
            co_await connectChannel(*channel, endpoints);
            connected = true;
            countTraffic();
            updateDeadline();
            startWriter();
            for (;;) {
                const v1::Envelope message = co_await channel->read(protocol::kMaxMessageBytes);
                countTraffic();
                accept(message);
            }
        }
    } catch (const std::exception& error) {
        fail(describe(error));
    }
    conclude();
}

void AsyncConnection::State::start(v1::Envelope message, std::chrono::milliseconds timeout,
                                   Finish finish) {
    const bool first = pending.empty();
    message.set_request(++lastRequest);
    pending.push_back({lastRequest, timeout, std::move(finish)});
    if (closed) {
        refusePending();
        return;
    }
    outgoing.push_back(std::move(message));
    if (connected) {
        if (first) {
            updateDeadline();
        }
        startWriter();
    }
}

void AsyncConnection::State::accept(const v1::Envelope& message) {
    if (message.request() == 0 && message.has_notify()) {
        std::vector<protocol::ChangedRecord> changes = readNotify(message.notify());
        // Ожидание перед Ping не начинается заново: сервер продлевает свой срок простоя только
        // сообщениями клиента.
        deliver([target = events, changes = std::move(changes)]() mutable {
            if (target->changed) {
                target->changed(std::move(changes));
            }
        });
        return;
    }
    if (message.request() == 0 && message.has_workspace_changed()) {
        deliver([target = events] {
            if (target->workspaceChanged) {
                target->workspaceChanged();
            }
        });
        return;
    }
    if (pending.empty() || message.request() != pending.front().number) {
        throw protocol::ProtocolError("Сервер ответил не на тот запрос");
    }
    // Остаётся в очереди, пока ответ не разобран: непонятный ответ - тоже отказ.
    pending.front().finish(&message, nullptr);
    pending.pop_front();
    updateDeadline();
}

void AsyncConnection::State::startWriter() {
    if (writing || outgoing.empty()) {
        return;
    }
    writing = true;
    asio::co_spawn(context, writeQueued(), asio::detached);
}

asio::awaitable<void> AsyncConnection::State::writeQueued() {
    try {
        while (!outgoing.empty()) {
            const v1::Envelope message = std::move(outgoing.front());
            outgoing.pop_front();
            co_await channel->write(message);
            countTraffic();
        }
    } catch (const std::exception& error) {
        fail(describe(error));
    }
    writing = false;
}

void AsyncConnection::State::updateDeadline() {
    if (!pending.empty()) {
        silence.cancel();
        channel->expiresAfter(pending.front().timeout);
        return;
    }
    channel->cancelDeadline();
    silence.expires_after(timeouts.silence);
    silence.async_wait([this](const error_code& error) {
        if (!error && !closed && pending.empty()) {
            ping();
        }
    });
}

void AsyncConnection::State::ping() {
    start(pingRequest(), timeouts.ping, [](const v1::Envelope* reply, const std::exception_ptr&) {
        if (reply != nullptr) {
            readPong(*reply);
        }
    });
}

void AsyncConnection::State::fail(const std::string& text) {
    if (reason.empty()) {
        reason = text;
    }
    silence.cancel();
    if (channel) {
        channel->close();
    }
}

void AsyncConnection::State::conclude() {
    closed = true;
    connected = false;
    outgoing.clear();
    silence.cancel();
    if (channel) {
        channel->cancelDeadline();
        countTraffic();
    }
    if (stopping) {
        return;
    }
    refusePending();
    deliver([target = events, text = reason] {
        if (target->closed) {
            target->closed(text);
        }
    });
}

void AsyncConnection::State::refusePending() {
    while (!stopping && !pending.empty()) {
        const Pending request = std::move(pending.front());
        pending.pop_front();
        // Каждому своё исключение: потоки не должны делить одно.
        request.finish(nullptr, std::make_exception_ptr(ConnectionError(std::string(reason))));
    }
}

std::string AsyncConnection::State::describe(const std::exception& error) const {
    return describeFailure(address, error, channel.get());
}

void AsyncConnection::State::countTraffic() noexcept {
    sent = channel->bytesSent();
    received = channel->bytesReceived();
}

void AsyncConnection::State::deliver(std::function<void()> action) {
    executor([alive = alive, action = std::move(action)] {
        if (*alive) {
            action();
        }
    });
}

AsyncConnection::AsyncConnection(ServerAddress address, Executor executor, ConnectionEvents events,
                                 ConnectionTimeouts timeouts)
    : state_(std::make_unique<State>(std::move(address), std::move(executor), std::move(events),
                                     timeouts)) {}

AsyncConnection::~AsyncConnection() = default;

void AsyncConnection::openInfobase(const std::string& name, SchemaOf schemaOf,
                                   Callback<OpenedInfobase> done) {
    // Сервер другой версии может не понять Handshake, поэтому сначала ServerInfo.
    State& state = *state_;
    state.send(
        serverInfoRequest(),
        [&state, handshake = handshakeRequest(name),
         opened = state.finishWith<OpenedInfobase>(
             [schemaOf = std::move(schemaOf)](const v1::Envelope& reply) {
                 return readHandshakeAccepted(reply, schemaOf);
             },
             std::move(done))](const v1::Envelope* reply, std::exception_ptr failure) mutable {
            if (reply != nullptr) {
                try {
                    throwIfRefused(*reply);
                    requireSameVersion(readServerInfo(*reply));
                } catch (const ServerError&) {
                    failure = std::current_exception();
                }
            }
            if (failure) {
                opened(nullptr, std::move(failure));
            } else {
                state.start(std::move(handshake), state.timeouts.request, std::move(opened));
            }
        });
}

void AsyncConnection::login(const std::string& login, const std::string& password,
                            Callback<User> done) {
    state_->send(authRequest(login, password),
                 state_->finishWith<User>(&readUser, std::move(done)));
}

void AsyncConnection::fetch(std::vector<protocol::FetchItem> items,
                            Callback<std::vector<protocol::FetchResult>> done) {
    v1::Envelope message = fetchRequest(items);
    state_->send(std::move(message), state_->finishWith<std::vector<protocol::FetchResult>>(
                                         [items = std::move(items)](const v1::Envelope& reply) {
                                             return readFetched(reply, items);
                                         },
                                         std::move(done)));
}

void AsyncConnection::commit(const kernel::Commit& commit,
                             Callback<std::vector<protocol::SavedRecord>> done,
                             const std::vector<kernel::Uuid>& postponed) {
    state_->send(commitRequest(commit, postponed),
                 state_->finishWith<std::vector<protocol::SavedRecord>>(
                     [commit](const v1::Envelope& reply) { return readCommitted(reply, commit); },
                     std::move(done)));
}

void AsyncConnection::subscribe(const std::vector<std::string>& records, Callback<void> done) {
    state_->send(subscribeRequest(records),
                 state_->finishWith<void>(&readSubscribed, std::move(done)));
}

void AsyncConnection::changeForms(const protocol::FormChanges& changes,
                                  Callback<protocol::WorkspaceState> done) {
    state_->send(changeFormsRequest(changes),
                 state_->finishWith<protocol::WorkspaceState>(&readWorkspace, std::move(done)));
}

void AsyncConnection::postpone(const kernel::Uuid& id, const protocol::Draft& draft,
                               const std::optional<kernel::Uuid>& replaces,
                               Callback<protocol::PostponeResult> done) {
    state_->send(postponeRequest(id, draft, replaces), state_->finishWith<protocol::PostponeResult>(
                                                           &readPostponeResult, std::move(done)));
}

void AsyncConnection::fetchPostponed(const kernel::Uuid& id,
                                     Callback<std::optional<protocol::Draft>> done) {
    state_->send(fetchPostponedRequest(id), state_->finishWith<std::optional<protocol::Draft>>(
                                                &readPostponedDraft, std::move(done)));
}

void AsyncConnection::list(const kernel::ListQuery& query, Callback<kernel::ListPage> done) {
    state_->send(listRequest(query),
                 state_->finishWith<kernel::ListPage>(
                     [fields = query.fields.size(), limit = query.limit](
                         const v1::Envelope& reply) { return readListed(reply, fields, limit); },
                     std::move(done)));
}

void AsyncConnection::fetchCatalog(Callback<protocol::Catalog> done) {
    state_->send(fetchCatalogRequest(),
                 state_->finishWith<protocol::Catalog>(&readCatalog, std::move(done)));
}

void AsyncConnection::fetchPresentations(const std::vector<protocol::RecordRef>& records,
                                         Callback<std::vector<kernel::Value>> done) {
    state_->send(presentationsRequest(records),
                 state_->finishWith<std::vector<kernel::Value>>(
                     [count = records.size()](const v1::Envelope& reply) {
                         return readPresentations(reply, count);
                     },
                     std::move(done)));
}

void AsyncConnection::fetchHistory(const protocol::HistoryQuery& query,
                                   Callback<protocol::History> done) {
    state_->send(historyRequest(query),
                 state_->finishWith<protocol::History>(&readHistory, std::move(done)));
}

void AsyncConnection::fetchVersion(const std::string& record, const kernel::Uuid& id,
                                   std::int64_t version,
                                   Callback<std::optional<kernel::RecordSnapshot>> done) {
    state_->send(versionRequest(record, id, version),
                 state_->finishWith<std::optional<kernel::RecordSnapshot>>(
                     [record, id](const v1::Envelope& reply) {
                         return readRecordVersion(reply, record, id);
                     },
                     std::move(done)));
}

Traffic AsyncConnection::traffic() const noexcept {
    return {state_->sent, state_->received};
}

} // namespace platform::client
