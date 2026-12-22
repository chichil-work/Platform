#include "NetworkServer.hpp"

#include <platform/kernel/Version.hpp>
#include <platform/protocol/MessageChannel.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/RecordCodec.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/system/error_code.hpp>
#include <boost/system/system_error.hpp>
#include <pthread.h>

#include <algorithm>
#include <csignal>
#include <cstddef>
#include <exception>
#include <set>
#include <sstream>
#include <thread>
#include <utility>

namespace platform::server {

namespace asio = boost::asio;
namespace v1 = protocol::v1;

using boost::system::error_code;
using protocol::ErrorCode;
using tcp = asio::ip::tcp;

namespace {

constexpr std::size_t kWorkers = 4;

// Пока жив, новые потоки рождаются с заблокированными SIGINT и SIGTERM.
class StopSignalsBlock {
public:
    StopSignalsBlock() noexcept {
        sigset_t signals;
        sigemptyset(&signals);
        sigaddset(&signals, SIGINT);
        sigaddset(&signals, SIGTERM);
        pthread_sigmask(SIG_BLOCK, &signals, &previous_);
    }
    StopSignalsBlock(const StopSignalsBlock&) = delete;
    StopSignalsBlock& operator=(const StopSignalsBlock&) = delete;
    ~StopSignalsBlock() { pthread_sigmask(SIG_SETMASK, &previous_, nullptr); }

private:
    sigset_t previous_{};
};

void setError(v1::Envelope& reply, ErrorCode code, const std::string& message) {
    v1::Error& error = *reply.mutable_error();
    error.set_code(static_cast<v1::ErrorCode>(code));
    error.set_message(message);
}

void loadCertificate(asio::ssl::context& tls, const NetworkSettings& settings) {
    // Иначе OpenSSL спросил бы пароль ключа в терминале.
    tls.set_password_callback(
        [](std::size_t, asio::ssl::context::password_purpose) { return std::string(); });
    error_code error;
    tls.use_certificate_chain_file(settings.certificate, error);
    if (error) {
        throw NetworkError("Не удалось прочитать сертификат " + settings.certificate + ": " +
                           error.message());
    }
    tls.use_private_key_file(settings.key, asio::ssl::context::pem, error);
    if (error) {
        throw NetworkError("Не удалось прочитать ключ " + settings.key +
                           " или он не от этого сертификата: " + error.message());
    }
}

// "platform 1, trade 2"
std::string moduleVersions(const Configuration& configuration) {
    std::string text;
    for (const kernel::ModuleDescriptor& descriptor : configuration.schema.modules()) {
        const auto updates = std::find_if(
            configuration.modules.begin(), configuration.modules.end(),
            [&](const storage::ModuleUpdates& item) { return item.module == descriptor.name; });
        const int version = updates == configuration.modules.end() ? 1 : updates->version;
        text += (text.empty() ? "" : ", ") + descriptor.name + " " + std::to_string(version);
    }
    return text;
}

} // namespace

struct NetworkServer::State {
    class Session;

    State(const NetworkSettings& settings, InfobaseRegistry& infobases,
          const Configuration& configuration, Log logLine, NetworkTimeouts limits);

    asio::awaitable<void> accept();
    asio::awaitable<InfobaseRegistry::Attempt> openInfobase(std::string name);

    asio::io_context context{1};
    asio::ssl::context tls{asio::ssl::context::tls_server};
    tcp::acceptor acceptor{context};
    InfobaseRegistry& registry;
    Log log;
    NetworkTimeouts timeouts;
    std::string fingerprint;
    std::string modules;
    tcp::endpoint endpoint;

    // Всё ниже - только из потока соединений, кроме создания и ожидания в start и stop.
    std::set<std::shared_ptr<Session>> sessions;
    bool stopping = false;
    std::unique_ptr<asio::thread_pool> workers;
    std::thread thread;
};

// Одно соединение. Живёт, пока работает run.
class NetworkServer::State::Session {
public:
    Session(tcp::socket socket, State& server)
        : server_(server), channel_(std::move(socket), server.tls) {}

    asio::awaitable<void> run();
    // Без начатого запроса соединение закрывается сразу, иначе - после ответа.
    void stop() noexcept {
        if (!busy_) {
            channel_.close();
        }
    }

private:
    asio::awaitable<v1::Envelope> answer(const v1::Envelope& request);
    asio::awaitable<void> handshake(const v1::Handshake& request, v1::Envelope& reply);

    State& server_;
    protocol::MessageChannel channel_;
    // Выбирается в Handshake.
    std::shared_ptr<OpenInfobase> infobase_;
    // Запрос принят, ответ ещё не отправлен.
    bool busy_ = false;
};

asio::awaitable<void> NetworkServer::State::Session::run() {
    channel_.expiresAfter(server_.timeouts.handshake);
    co_await channel_.stream().async_handshake(asio::ssl::stream_base::server, asio::use_awaitable);
    while (!server_.stopping) {
        const std::size_t limit =
            infobase_ ? protocol::kMaxMessageBytes : protocol::kMaxGreetingBytes;
        const v1::Envelope request = co_await channel_.read(limit);
        busy_ = true;
        // ServerInfo и Ping до Handshake срок не продлевают.
        const bool renews = infobase_ != nullptr || request.has_handshake();
        if (renews) {
            channel_.cancelDeadline();
        }
        const v1::Envelope reply = co_await answer(request);
        if (renews) {
            channel_.expiresAfter(infobase_ ? server_.timeouts.idle : server_.timeouts.handshake);
        }
        co_await channel_.write(reply);
        busy_ = false;
    }
}

asio::awaitable<v1::Envelope> NetworkServer::State::Session::answer(const v1::Envelope& request) {
    v1::Envelope reply;
    reply.set_request(request.request());
    switch (request.body_case()) {
    case v1::Envelope::kServerInfoRequest:
        // Файлы клиента сервер начнёт раздавать на этапе 5 (D-071).
        reply.mutable_server_info()->set_platform_version(std::string(kernel::version()));
        break;
    case v1::Envelope::kPing:
        reply.mutable_pong();
        break;
    case v1::Envelope::kHandshake:
        co_await handshake(request.handshake(), reply);
        break;
    default:
        setError(reply, ErrorCode::BadRequest, "Сервер не знает такого запроса");
        break;
    }
    co_return reply;
}

asio::awaitable<void> NetworkServer::State::Session::handshake(const v1::Handshake& request,
                                                               v1::Envelope& reply) {
    if (infobase_) {
        setError(reply, ErrorCode::BadRequest, "Информационная база уже выбрана");
        co_return;
    }
    if (request.protocol_version() != protocol::kProtocolVersion ||
        request.platform_version() != kernel::version()) {
        setError(reply, ErrorCode::VersionMismatch,
                 "Клиент другой версии. Версия сервера: " + std::string(kernel::version()));
        co_return;
    }
    if (request.schema_fingerprint() != server_.fingerprint) {
        setError(reply, ErrorCode::SchemaMismatch,
                 "Модули клиента не такие, как на сервере. Модули сервера: " + server_.modules);
        co_return;
    }

    InfobaseRegistry::Attempt attempt;
    std::string failure;
    try {
        asio::awaitable<InfobaseRegistry::Attempt> work = server_.openInfobase(request.infobase());
        attempt = co_await asio::co_spawn(*server_.workers, std::move(work), asio::use_awaitable);
    } catch (const std::exception& error) {
        failure = error.what();
    }
    if (!failure.empty()) {
        // Подробности - администратору, а не клиенту (D-067).
        server_.log("Не удалось открыть информационную базу: " + failure);
        setError(reply, ErrorCode::Internal, "Ошибка сервера, обратитесь к администратору");
        co_return;
    }
    switch (attempt.refusal) {
    case InfobaseRegistry::Refusal::None:
        infobase_ = std::move(attempt.infobase);
        reply.mutable_handshake_accepted();
        break;
    case InfobaseRegistry::Refusal::NotFound:
        setError(reply, ErrorCode::InfobaseNotFound, "Такой информационной базы на сервере нет");
        break;
    case InfobaseRegistry::Refusal::NotUpdated:
        setError(reply, ErrorCode::InfobaseNotUpdated,
                 "Информационная база не обновлена под версию сервера, обратитесь к "
                 "администратору");
        break;
    case InfobaseRegistry::Refusal::Unavailable:
        setError(reply, ErrorCode::InfobaseUnavailable,
                 "Информационная база сейчас недоступна, обратитесь к администратору");
        break;
    case InfobaseRegistry::Refusal::Checking:
        setError(reply, ErrorCode::InfobaseUnavailable,
                 "Сервер проверяет информационную базу, повторите через минуту");
        break;
    }
}

NetworkServer::State::State(const NetworkSettings& settings, InfobaseRegistry& infobases,
                            const Configuration& configuration, Log logLine, NetworkTimeouts limits)
    : registry(infobases), log(std::move(logLine)), timeouts(limits),
      fingerprint(protocol::schemaFingerprint(configuration.schema)),
      modules(moduleVersions(configuration)) {
    protocol::requireModernTls(tls);
    loadCertificate(tls, settings);

    error_code error;
    const asio::ip::address address = asio::ip::make_address(settings.address, error);
    if (error) {
        throw NetworkError("Неверный адрес сервера \"" + settings.address + "\": нужен IP-адрес");
    }
    try {
        const tcp::endpoint requested(address, settings.port);
        acceptor.open(requested.protocol());
        acceptor.set_option(tcp::acceptor::reuse_address(true));
        acceptor.bind(requested);
        acceptor.listen();
        endpoint = acceptor.local_endpoint();
    } catch (const boost::system::system_error& failure) {
        throw NetworkError("Не удалось занять адрес " + settings.address + ":" +
                           std::to_string(settings.port) + ": " + failure.code().message());
    }
}

asio::awaitable<InfobaseRegistry::Attempt> NetworkServer::State::openInfobase(std::string name) {
    co_return registry.open(name);
}

asio::awaitable<void> NetworkServer::State::accept() {
    asio::steady_timer pause(context);
    while (!stopping) {
        error_code error;
        tcp::socket socket =
            co_await acceptor.async_accept(asio::redirect_error(asio::use_awaitable, error));
        if (stopping) {
            co_return;
        }
        if (error) {
            // Например, кончились дескрипторы: подождать, а не крутиться вхолостую.
            pause.expires_after(std::chrono::milliseconds(100));
            co_await pause.async_wait(asio::redirect_error(asio::use_awaitable, error));
            continue;
        }
        const auto session = std::make_shared<Session>(std::move(socket), *this);
        sessions.insert(session);
        // Ошибка соединения - обычное дело: клиент ушёл, прислал не то или вышел срок.
        asio::co_spawn(context, session->run(),
                       [this, session](std::exception_ptr) { sessions.erase(session); });
    }
}

NetworkServer::NetworkServer(const NetworkSettings& settings, InfobaseRegistry& registry,
                             const Configuration& configuration, Log log, NetworkTimeouts timeouts)
    : state_(std::make_unique<State>(settings, registry, configuration, std::move(log), timeouts)) {
}

NetworkServer::~NetworkServer() {
    stop();
}

std::string NetworkServer::address() const {
    std::ostringstream text;
    text << state_->endpoint;
    return text.str();
}

std::uint16_t NetworkServer::port() const {
    return state_->endpoint.port();
}

void NetworkServer::start() {
    const StopSignalsBlock block;
    State& state = *state_;
    state.workers = std::make_unique<asio::thread_pool>(kWorkers);
    asio::co_spawn(state.context, state.accept(), asio::detached);
    state.thread = std::thread([&state] { state.context.run(); });
}

void NetworkServer::stop() {
    State& state = *state_;
    if (!state.thread.joinable()) {
        return;
    }
    asio::post(state.context, [&state] {
        state.stopping = true;
        error_code ignored;
        state.acceptor.close(ignored);
        for (const auto& session : state.sessions) {
            session->stop();
        }
    });
    // Поток завершится, когда закончится последнее соединение.
    state.thread.join();
    state.workers->join();
}

} // namespace platform::server
