#include "SameSchema.hpp"
#include "StubServer.hpp"
#include "TestCertificate.hpp"
#include <platform/client/AsyncConnection.hpp>
#include <platform/client/TaskQueue.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/protocol/Protocol.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using platform::client::AsyncConnection;
using platform::client::ConnectionError;
using platform::client::ConnectionEvents;
using platform::client::ConnectionTimeouts;
using platform::client::OpenedInfobase;
using platform::client::Result;
using platform::client::ServerAddress;
using platform::client::ServerError;
using platform::client::TaskQueue;
using platform::client::waitReply;
using platform::client::test::sameSchema;
using platform::client::test::StubReply;
using platform::client::test::StubServer;
using platform::client::test::TestCertificate;
using platform::kernel::Schema;
using platform::protocol::ErrorCode;

namespace {

namespace asio = boost::asio;
using tcp = asio::ip::tcp;

Schema emptySchema() {
    return platform::kernel::SchemaBuilder().build();
}

} // namespace

TEST(AsyncConnection, ReportsLostServer) {
    const auto waitForClose = [](const ServerAddress& address, ConnectionTimeouts timeouts) {
        TaskQueue queue;
        std::string closed;
        const AsyncConnection client(
            address, queue.executor(),
            {.closed = [&closed](const std::string& reason) { closed = reason; }}, timeouts);
        EXPECT_TRUE(queue.runUntil([&] { return !closed.empty(); }, 10s));
        return closed;
    };
    {
        SCOPED_TRACE("сервер замолчал, а запросов нет");
        const StubServer server(StubReply::None);
        const std::string reason = waitForClose(server.address(), {60s, 100ms, 100ms});
        EXPECT_NE(reason.find("не ответил вовремя"), std::string::npos) << reason;
    }
    {
        SCOPED_TRACE("сервер не ответил на запрос");
        const StubServer server(StubReply::None);
        TaskQueue queue;
        std::vector<std::string> order;
        AsyncConnection client(
            server.address(), queue.executor(),
            {.closed = [&order](const std::string&) { order.push_back("closed"); }},
            {2s, 60s, 60s});
        const auto request = [&] {
            client.openInfobase("demo", sameSchema(emptySchema()),
                                [&order](Result<OpenedInfobase> result) {
                                    EXPECT_THROW(result.get(), ConnectionError);
                                    order.push_back("refused");
                                });
        };
        request();
        request();
        EXPECT_TRUE(queue.runUntil([&] { return order.size() == 3; }, 10s));
        EXPECT_EQ(order, (std::vector<std::string>{"refused", "refused", "closed"}));
        // Запрос после потери связи тоже получает отказ, а не пропадает.
        request();
        EXPECT_TRUE(queue.runUntil([&] { return order.size() == 4; }, 10s));
    }
    {
        SCOPED_TRACE("сервер закрыл соединение, не ответив");
        const StubServer server(StubReply::HangUp);
        TaskQueue queue;
        std::string closed;
        AsyncConnection client(
            server.address(), queue.executor(),
            {.closed = [&closed](const std::string& reason) { closed = reason; }});
        bool refused = false;
        client.openInfobase("demo", sameSchema(emptySchema()),
                            [&refused](Result<OpenedInfobase> result) {
                                EXPECT_THROW(result.get(), ConnectionError);
                                refused = true;
                            });
        EXPECT_TRUE(queue.runUntil([&] { return !closed.empty(); }, 10s));
        EXPECT_TRUE(refused);
        EXPECT_NE(closed.find("Нет связи с сервером"), std::string::npos) << closed;
    }
    {
        SCOPED_TRACE("подключиться нельзя");
        const StubServer server(StubReply::Refuse);
        const StubServer outdated(StubReply::Refuse, "", -60);
        const TestCertificate stranger;
        // Порт занят, но соединений на нём никто не принимает.
        asio::io_context context;
        const tcp::acceptor deaf = [&context] {
            tcp::acceptor acceptor(context, tcp::v4());
            acceptor.bind(tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0));
            return acceptor;
        }();
        const std::string trusted = server.address().trustedCertificates;
        const std::uint16_t port = server.address().port;
        const std::vector<std::pair<ServerAddress, std::string>> cases = {
            {{"127.0.0.1", deaf.local_endpoint().port(), trusted}, "Нет связи с сервером"},
            {{"127.0.0.1", port, stranger.certificateFile()}, "нет доверия"},
            {{"127.0.0.1", port, "/nonexistent/server.crt"}, "/nonexistent/server.crt"},
            // Сертификат теста выдан только для 127.0.0.1.
            {{"localhost", port, trusted}, "нет адреса localhost"},
            {outdated.address(), "истёк"}};
        for (const auto& [address, expected] : cases) {
            const std::string reason = waitForClose(address, {});
            EXPECT_NE(reason.find(expected), std::string::npos) << reason;
        }
    }
}

// Клиент другой версии не работает, соединение остаётся открытым (D-071).
TEST(AsyncConnection, RefusesOtherVersion) {
    const StubServer server(StubReply::Refuse, "0.0.0");
    TaskQueue queue;
    AsyncConnection client(server.address(), queue.executor(), {});
    for (int attempt = 0; attempt < 2; ++attempt) {
        try {
            waitReply<OpenedInfobase>(queue, [&](auto done) {
                client.openInfobase("demo", sameSchema(emptySchema()), done);
            });
            ADD_FAILURE() << "отказа нет";
        } catch (const ServerError& error) {
            EXPECT_EQ(error.code(), ErrorCode::VersionMismatch) << error.what();
        }
    }
}

// После уничтожения соединения вызывающий не получает ничего.
TEST(AsyncConnection, DestroyedConnectionIsSilent) {
    const StubServer server(StubReply::Refuse);
    TaskQueue queue;
    int called = 0;
    const auto count = [&called](const Result<OpenedInfobase>&) { ++called; };
    {
        SCOPED_TRACE("ответ уже в очереди");
        std::promise<void> posted;
        {
            AsyncConnection client(server.address(),
                                   [&](std::function<void()> task) {
                                       queue.post(std::move(task));
                                       posted.set_value();
                                   },
                                   {});
            client.openInfobase("demo", sameSchema(emptySchema()), count);
            ASSERT_EQ(posted.get_future().wait_for(10s), std::future_status::ready);
        }
        EXPECT_FALSE(queue.runUntil([&] { return called > 0; }, 0ms));
    }
    {
        SCOPED_TRACE("запрос без ответа");
        {
            AsyncConnection client(server.address(), queue.executor(), {});
            client.openInfobase("demo", sameSchema(emptySchema()), count);
        }
        EXPECT_FALSE(queue.runUntil([&] { return called > 0; }, 0ms));
    }
    {
        SCOPED_TRACE("уничтожено из своего же ответа");
        auto client = std::make_unique<AsyncConnection>(server.address(), queue.executor(),
                                                        ConnectionEvents{});
        client->openInfobase("demo", sameSchema(emptySchema()), [&](Result<OpenedInfobase> result) {
            client.reset();
            EXPECT_THROW(result.get(), ServerError);
            ++called;
        });
        EXPECT_TRUE(queue.runUntil([&] { return called == 1; }, 10s));
    }
}
