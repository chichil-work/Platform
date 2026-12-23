#pragma once

#include "InfobaseRegistry.hpp"
#include "Login.hpp"
#include "NetworkServer.hpp"
#include "ServedInfobase.hpp"
#include <platform/kernel/Schema.hpp>
#include <platform/protocol/MessageChannel.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/thread_pool.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace platform::server {

// Общее для всех соединений сервера. Всё, кроме log, workers и registry, - только из потока
// сети.
struct SessionContext {
    InfobaseRegistry& registry;
    NetworkServer::Log log;
    NetworkTimeouts timeouts;
    // Своя копия: конфигурация, переданная в конструктор сервера, может жить меньше него.
    kernel::Schema schema;
    std::string fingerprint;
    // "platform 1, trade 2" - для отказа клиенту с другими модулями.
    std::string modules;
    // Базы, у которых сейчас есть сессии.
    ServedInfobases served = {};
    // Общие потоки: открытие закрытой базы и проверка пароля (D-083). Создаёт start.
    std::unique_ptr<boost::asio::thread_pool> workers = {};
    // Закрывает соединения потерянных баз.
    std::function<void()> closeLost = {};
    bool stopping = false;
};

// Одно соединение. Живёт, пока работает run, только в потоке сети.
class Session {
public:
    // tls и server должны жить дольше.
    Session(boost::asio::ip::tcp::socket socket, boost::asio::ssl::context& tls,
            SessionContext& server);

    boost::asio::awaitable<void> run();
    // Без начатого запроса соединение закрывается сразу, иначе - после ответа. Задержка входа
    // прерывается.
    void stop() noexcept;
    // Если база потеряна (D-082): без начатого запроса соединение закрывается сразу, иначе его
    // закроет run после ответа.
    void closeIfLost() noexcept;

private:
    boost::asio::awaitable<protocol::v1::Envelope> answer(const protocol::v1::Envelope& request);
    boost::asio::awaitable<void> handshake(const protocol::v1::Handshake& request,
                                           protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> login(const protocol::v1::Auth& request,
                                       protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> fetch(const protocol::v1::Fetch& request,
                                       protocol::v1::Envelope& reply);
    boost::asio::awaitable<void> commit(const protocol::v1::Commit& request,
                                        protocol::v1::Envelope& reply);
    bool lost() const noexcept;
    // Ответ на запрос к потерянной базе. Заодно закрывает остальные её соединения.
    void replyLost(protocol::v1::Envelope& reply);

    SessionContext& server_;
    protocol::MessageChannel channel_;
    boost::asio::steady_timer delay_;
    // До входа срок общий на всё: отказы и Ping его не продлевают.
    std::chrono::steady_clock::time_point greetingDeadline_;
    // Выбирается в Handshake.
    std::shared_ptr<ServedInfobase> infobase_;
    // После входа.
    std::optional<LoginUser> user_;
    // Запрос принят, ответ ещё не отправлен.
    bool busy_ = false;
};

} // namespace platform::server
