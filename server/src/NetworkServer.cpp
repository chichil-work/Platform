#include "NetworkServer.hpp"

#include "network/RunOnWorkers.hpp"
#include "network/Session.hpp"
#include "network/StopSignalsBlock.hpp"
#include <platform/protocol/Protocol.hpp>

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

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <set>
#include <sstream>
#include <thread>
#include <utility>

namespace platform::server {

namespace asio = boost::asio;

using boost::system::error_code;
using tcp = asio::ip::tcp;

namespace {

// Открытие закрытой базы и проверка пароля. Запросы к базе идут в её потоках (D-083).
constexpr std::size_t kSharedWorkers = 2;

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
    State(const NetworkSettings& settings, InfobaseRegistry& infobases,
          const Configuration& configuration, Log logLine, NetworkTimeouts limits);

    asio::awaitable<void> accept();
    asio::awaitable<void> watch();
    void closeLost();

    asio::io_context context{1};
    asio::ssl::context tls{asio::ssl::context::tls_server};
    tcp::acceptor acceptor{context};
    tcp::endpoint endpoint;
    asio::steady_timer checkTimer{context};
    SessionContext shared;

    // Всё ниже - только из потока соединений, кроме создания и ожидания в start и stop.
    std::set<std::shared_ptr<Session>> sessions;
    std::thread thread;
};

NetworkServer::State::State(const NetworkSettings& settings, InfobaseRegistry& infobases,
                            const Configuration& configuration, Log logLine, NetworkTimeouts limits)
    : shared{infobases,
             std::move(logLine),
             limits,
             configuration.schema,
             protocol::schemaFingerprint(configuration.schema),
             moduleVersions(configuration)} {
    shared.closeLost = [this] { closeLost(); };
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

asio::awaitable<void> NetworkServer::State::accept() {
    asio::steady_timer pause(context);
    while (!shared.stopping) {
        error_code error;
        tcp::socket socket =
            co_await acceptor.async_accept(asio::redirect_error(asio::use_awaitable, error));
        if (shared.stopping) {
            co_return;
        }
        if (error) {
            // Например, кончились дескрипторы: подождать, а не крутиться вхолостую.
            pause.expires_after(std::chrono::milliseconds(100));
            co_await pause.async_wait(asio::redirect_error(asio::use_awaitable, error));
            continue;
        }
        const auto session = std::make_shared<Session>(std::move(socket), tls, shared);
        sessions.insert(session);
        // Ошибка соединения - обычное дело: клиент ушёл, прислал не то или вышел срок.
        asio::co_spawn(context, session->run(),
                       [this, session](std::exception_ptr) { sessions.erase(session); });
    }
}

// Проверяет блокировки в общем потоке и закрывает соединения потерянных баз (D-082).
asio::awaitable<void> NetworkServer::State::watch() {
    while (!shared.stopping) {
        checkTimer.expires_after(shared.timeouts.connectionCheck);
        error_code cancelled;
        co_await checkTimer.async_wait(asio::redirect_error(asio::use_awaitable, cancelled));
        if (shared.stopping) {
            co_return;
        }
        try {
            auto job = [&registry = shared.registry] { registry.checkConnections(); };
            co_await runOnWorkers(*shared.workers, std::move(job));
        } catch (const std::exception& error) {
            shared.log(std::string("Не удалось проверить подключения к PostgreSQL: ") +
                       error.what());
        }
        closeLost();
    }
}

void NetworkServer::State::closeLost() {
    for (const auto& session : sessions) {
        session->closeIfLost();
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
    state.shared.workers = std::make_unique<asio::thread_pool>(kSharedWorkers);
    asio::co_spawn(state.context, state.accept(), asio::detached);
    asio::co_spawn(state.context, state.watch(), asio::detached);
    state.thread = std::thread([&state] { state.context.run(); });
}

void NetworkServer::stop() {
    State& state = *state_;
    if (!state.thread.joinable()) {
        return;
    }
    asio::post(state.context, [&state] {
        state.shared.stopping = true;
        error_code ignored;
        state.acceptor.close(ignored);
        state.checkTimer.cancel();
        for (const auto& session : state.sessions) {
            session->stop();
        }
    });
    // Поток завершится, когда закончится последнее соединение. Вместе с последним соединением
    // базы дожидаются её потоков, поэтому остаются только общие.
    state.thread.join();
    state.shared.workers->join();
}

} // namespace platform::server
