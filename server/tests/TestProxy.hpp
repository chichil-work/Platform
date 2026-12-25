#pragma once

#include <platform/client/ConnectionTypes.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/buffer.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/write.hpp>
#include <boost/system/error_code.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

namespace platform::server::test {

// Посредник между клиентом и сервером на 127.0.0.1: рвёт связь тогда, когда это нужно тесту, и
// сохраняет клиенту адрес, когда сервер перезапущен на другом порту.
class TestProxy {
public:
    explicit TestProxy(std::uint16_t server) : server_(server) {
        boost::asio::co_spawn(context_, serve(), boost::asio::detached);
        thread_ = std::thread([this] { context_.run(); });
    }
    TestProxy(const TestProxy&) = delete;
    TestProxy& operator=(const TestProxy&) = delete;
    ~TestProxy() {
        context_.stop();
        thread_.join();
    }

    // Адрес server, но через посредника.
    client::ServerAddress address(client::ServerAddress server) const {
        server.port = port_;
        return server;
    }

    // Следующие вызовы действуют по порядку, но не сразу.

    // Куда направлять новые соединения.
    void connectTo(std::uint16_t server) {
        boost::asio::post(context_, [this, server] { server_ = server; });
    }
    // Ответы сервера пропадают, пока не вызван cut.
    void dropReplies() {
        boost::asio::post(context_, [this] { dropping_ = true; });
    }
    // Запросы клиента пропадают, пока не вызван cut.
    void dropRequests() {
        boost::asio::post(context_, [this] { droppingRequests_ = true; });
    }
    // Клиент перестаёт читать: посредник берёт начало следующего ответа и дальше ждёт.
    void holdReplies() {
        boost::asio::post(context_, [this] { holding_ = true; });
    }
    // Ответ после holdReplies уже начался.
    bool isReplyHeld() const { return replyHeld_; }
    // Рвёт все соединения. Новые работают как обычно.
    void cut() {
        boost::asio::post(context_, [this] {
            for (const std::shared_ptr<Link>& link : links_) {
                link->close();
            }
            links_.clear();
            dropping_ = false;
            droppingRequests_ = false;
            holding_ = false;
        });
    }

private:
    using Tcp = boost::asio::ip::tcp;

    struct Link {
        explicit Link(Tcp::socket accepted)
            : client(std::move(accepted)), server(client.get_executor()) {}

        void close() {
            boost::system::error_code ignored;
            client.close(ignored);
            server.close(ignored);
        }

        Tcp::socket client;
        Tcp::socket server;
    };

    static Tcp::endpoint local(std::uint16_t port) {
        return {boost::asio::ip::make_address("127.0.0.1"), port};
    }

    boost::asio::awaitable<void> serve() {
        for (;;) {
            Tcp::socket accepted = co_await acceptor_.async_accept(boost::asio::use_awaitable);
            const auto link = std::make_shared<Link>(std::move(accepted));
            boost::system::error_code refused;
            co_await link->server.async_connect(
                local(server_), boost::asio::redirect_error(boost::asio::use_awaitable, refused));
            if (refused) {
                // Сервер остановлен: клиент увидит закрытое соединение.
                continue;
            }
            links_.push_back(link);
            boost::asio::co_spawn(context_, forward(link, false), boost::asio::detached);
            boost::asio::co_spawn(context_, forward(link, true), boost::asio::detached);
        }
    }

    // replies - от сервера к клиенту.
    boost::asio::awaitable<void> forward(std::shared_ptr<Link> link, bool replies) {
        Tcp::socket& from = replies ? link->server : link->client;
        Tcp::socket& to = replies ? link->client : link->server;
        std::array<char, 16384> bytes{};
        try {
            for (;;) {
                const std::size_t size = co_await from.async_read_some(boost::asio::buffer(bytes),
                                                                       boost::asio::use_awaitable);
                if (replies && holding_) {
                    replyHeld_ = true;
                    boost::asio::steady_timer never(context_,
                                                    boost::asio::steady_timer::time_point::max());
                    co_await never.async_wait(boost::asio::use_awaitable);
                }
                if (!(replies ? dropping_ : droppingRequests_)) {
                    co_await boost::asio::async_write(to, boost::asio::buffer(bytes, size),
                                                      boost::asio::use_awaitable);
                }
            }
        } catch (const std::exception&) {
            // Одна из сторон закрыла соединение.
            link->close();
        }
    }

    boost::asio::io_context context_{1};
    Tcp::acceptor acceptor_{context_, local(0)};
    const std::uint16_t port_ = acceptor_.local_endpoint().port();
    // Остальное меняет только thread_.
    std::uint16_t server_;
    bool dropping_ = false;
    bool droppingRequests_ = false;
    bool holding_ = false;
    std::atomic<bool> replyHeld_ = false;
    std::vector<std::shared_ptr<Link>> links_;
    std::thread thread_;
};

} // namespace platform::server::test
