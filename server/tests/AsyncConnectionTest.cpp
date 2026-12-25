#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "TestCertificate.hpp"
#include <platform/client/AsyncConnection.hpp>
#include <platform/client/ServerConnection.hpp>
#include <platform/client/TaskQueue.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/system/error_code.hpp>
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using platform::client::AsyncConnection;
using platform::client::CommitConflict;
using platform::client::ConnectionError;
using platform::client::ConnectionEvents;
using platform::client::ConnectionTimeouts;
using platform::client::Result;
using platform::client::ServerAddress;
using platform::client::ServerConnection;
using platform::client::ServerError;
using platform::client::TaskQueue;
using platform::client::Traffic;
using platform::client::User;
using platform::client::waitReply;
using platform::kernel::kAdministratorUserId;
using platform::kernel::Record;
using platform::kernel::Schema;
using platform::kernel::Uuid;
using platform::protocol::ChangedRecord;
using platform::protocol::ErrorCode;
using platform::protocol::FetchResult;
using platform::protocol::FetchStatus;
using platform::protocol::SavedRecord;
using platform::server::InfobaseManager;
using platform::server::OpenedInfobases;
using platform::server::test::InfobaseTest;
using platform::server::test::RunningServer;
using platform::server::test::TestCertificate;
using platform::storage::DatabaseEngine;
using platform::storage::DatabaseServer;

namespace {

namespace asio = boost::asio;
using tcp = asio::ip::tcp;

Schema emptySchema() {
    return platform::kernel::SchemaBuilder().build();
}

// Сервер без PostgreSQL: на любую базу отвечает ошибкой Internal.
InfobaseManager withoutDatabases() {
    return {DatabaseServer::create(DatabaseEngine::PostgreSql, "host=/nonexistent"),
            {emptySchema(), {}}};
}

// Принимает одно соединение, проходит рукопожатие TLS и больше не отвечает ни на что.
class SilentServer {
public:
    SilentServer() {
        tls_.use_certificate_chain_file(certificate_.certificateFile());
        tls_.use_private_key_file(certificate_.keyFile(), asio::ssl::context::pem);
        thread_ = std::thread([this] { serve(); });
    }
    SilentServer(const SilentServer&) = delete;
    SilentServer& operator=(const SilentServer&) = delete;
    ~SilentServer() {
        {
            // Если клиент так и не подключился, поток ещё ждёт соединения.
            asio::io_context context;
            tcp::socket socket(context);
            boost::system::error_code ignored;
            socket.connect(endpoint_, ignored);
        }
        thread_.join();
    }

    ServerAddress address() const {
        return {"127.0.0.1", endpoint_.port(), certificate_.certificateFile()};
    }

private:
    void serve() {
        boost::system::error_code error;
        asio::ssl::stream<tcp::socket> stream(acceptor_.accept(), tls_);
        stream.handshake(asio::ssl::stream_base::server, error);
        std::array<char, 1024> bytes{};
        while (!error) {
            stream.read_some(asio::buffer(bytes), error);
        }
    }

    const TestCertificate certificate_;
    asio::io_context context_;
    asio::ssl::context tls_{asio::ssl::context::tls_server};
    tcp::acceptor acceptor_{context_, tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0)};
    const tcp::endpoint endpoint_ = acceptor_.local_endpoint();
    std::thread thread_;
};

} // namespace

// Ответы и уведомления приходят по порядку и только через очередь вызывающего (D-096), а Ping не
// даёт серверу закрыть соединение за простой (D-093).
TEST_F(InfobaseTest, AsyncClientWorks) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    OpenedInfobases opened = databases.openAll(1);
    // Без сообщений сервер закрывает соединение через 2 секунды.
    const RunningServer server(manager(schema), std::move(opened), {10s, 2s});

    TaskQueue queue;
    std::vector<ChangedRecord> heard;
    std::string closed;
    const ConnectionEvents events{
        [&heard](std::vector<ChangedRecord> changes) { heard = std::move(changes); },
        [&closed](const std::string& reason) { closed = reason; }};
    AsyncConnection client(server.address(), queue.executor(), events, {10s, 200ms, 10s});

    // После отказа можно попробовать ещё раз на том же соединении.
    try {
        waitReply<Uuid>(queue, [&](auto done) { client.openInfobase(name_, emptySchema(), done); });
        ADD_FAILURE() << "отказа нет";
    } catch (const ServerError& error) {
        EXPECT_EQ(error.code(), ErrorCode::SchemaMismatch);
    }
    const Uuid opening =
        waitReply<Uuid>(queue, [&](auto done) { client.openInfobase(name_, schema, done); });
    {
        // Пока база открыта, её номер у всех один.
        AsyncConnection other(server.address(), queue.executor(), {});
        EXPECT_EQ(opening, waitReply<Uuid>(
                               queue, [&](auto done) { other.openInfobase(name_, schema, done); }));
    }
    const User user =
        waitReply<User>(queue, [&](auto done) { client.login("admin", "секрет", done); });
    EXPECT_EQ(user.id, kAdministratorUserId);
    waitReply<void>(queue, [&](auto done) { client.subscribe({"trade_product"}, done); });

    // Второй запрос отправлен, не дожидаясь первого.
    Record product = Record::create(schema.get("trade_product"));
    product.set("title", std::string("Болт"));
    std::vector<std::string> answers;
    client.commit({Uuid::generateV7(), {product.collectChanges()}},
                  [&](Result<std::vector<SavedRecord>> result) {
                      product.acceptChanges(result.get().at(0).stamp.value());
                      answers.push_back("commit");
                  });
    client.fetch({{"trade_product", product.id()}}, [&](Result<std::vector<FetchResult>> result) {
        EXPECT_EQ(result.get().at(0).status, FetchStatus::Changed);
        answers.push_back("fetch");
    });
    EXPECT_TRUE(queue.runUntil([&] { return answers.size() == 2; }, 10s));
    EXPECT_EQ(answers, (std::vector<std::string>{"commit", "fetch"}));

    // Дольше срока простоя сервера.
    EXPECT_FALSE(queue.runUntil([&] { return !closed.empty(); }, 3s)) << closed;

    Record changed = product;
    changed.set("title", std::string("Гайка"));
    {
        ServerConnection author(server.address());
        author.openInfobase(name_, schema);
        author.login("admin", "секрет");
        author.commit({Uuid::generateV7(), {changed.collectChanges()}});
    }
    ASSERT_TRUE(queue.runUntil([&] { return !heard.empty(); }, 10s));
    EXPECT_EQ(heard[0].id, product.id());
    EXPECT_EQ(heard[0].version, 2);

    const Traffic before = client.traffic();
    product.set("title", std::string("Шайба"));
    const auto commitStale = [&](auto done) {
        client.commit({Uuid::generateV7(), {product.collectChanges()}}, done);
    };
    EXPECT_THROW(waitReply<std::vector<SavedRecord>>(queue, commitStale), CommitConflict);
    const Traffic after = client.traffic();
    EXPECT_GT(after.sent, before.sent);
    EXPECT_GT(after.received, before.received);
    EXPECT_TRUE(closed.empty()) << closed;
}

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
        const SilentServer server;
        const std::string reason = waitForClose(server.address(), {60s, 100ms, 100ms});
        EXPECT_NE(reason.find("не ответил вовремя"), std::string::npos) << reason;
    }
    {
        SCOPED_TRACE("сервер не ответил на запрос");
        const SilentServer server;
        TaskQueue queue;
        std::vector<std::string> order;
        AsyncConnection client(
            server.address(), queue.executor(),
            {.closed = [&order](const std::string&) { order.push_back("closed"); }},
            {2s, 60s, 60s});
        const auto request = [&] {
            client.openInfobase("demo", emptySchema(), [&order](Result<Uuid> result) {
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
        SCOPED_TRACE("подключиться нельзя");
        const RunningServer server(withoutDatabases());
        const RunningServer outdated(withoutDatabases(), {}, {}, nullptr,
                                     std::make_shared<TestCertificate>(-60));
        const TestCertificate stranger;
        // Порт занят, но соединений на нём никто не принимает.
        asio::io_context context;
        const tcp::acceptor deaf = [&context] {
            tcp::acceptor acceptor(context, tcp::v4());
            acceptor.bind(tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0));
            return acceptor;
        }();
        const std::string trusted = server.address().trustedCertificates;
        const std::vector<std::pair<ServerAddress, std::string>> cases = {
            {{"127.0.0.1", deaf.local_endpoint().port(), trusted}, "Нет связи с сервером"},
            {{"127.0.0.1", server.port(), stranger.certificateFile()}, "нет доверия"},
            {{"127.0.0.1", server.port(), "/nonexistent/server.crt"}, "/nonexistent/server.crt"},
            // Сертификат теста выдан только для 127.0.0.1.
            {{"localhost", server.port(), trusted}, "нет адреса localhost"},
            {outdated.address(), "истёк"}};
        for (const auto& [address, expected] : cases) {
            const std::string reason = waitForClose(address, {});
            EXPECT_NE(reason.find(expected), std::string::npos) << reason;
        }
    }
}

// После уничтожения соединения вызывающий не получает ничего.
TEST(AsyncConnection, DestroyedConnectionIsSilent) {
    const RunningServer server(withoutDatabases());
    TaskQueue queue;
    int called = 0;
    const auto count = [&called](const Result<Uuid>&) { ++called; };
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
            client.openInfobase("demo", emptySchema(), count);
            ASSERT_EQ(posted.get_future().wait_for(10s), std::future_status::ready);
        }
        EXPECT_FALSE(queue.runUntil([&] { return called > 0; }, 0ms));
    }
    {
        SCOPED_TRACE("запрос без ответа");
        {
            AsyncConnection client(server.address(), queue.executor(), {});
            client.openInfobase("demo", emptySchema(), count);
        }
        EXPECT_FALSE(queue.runUntil([&] { return called > 0; }, 0ms));
    }
    {
        SCOPED_TRACE("уничтожено из своего же ответа");
        auto client = std::make_unique<AsyncConnection>(server.address(), queue.executor(),
                                                        ConnectionEvents{});
        client->openInfobase("demo", emptySchema(), [&](Result<Uuid> result) {
            client.reset();
            EXPECT_THROW(result.get(), ServerError);
            ++called;
        });
        EXPECT_TRUE(queue.runUntil([&] { return called == 1; }, 10s));
    }
}
