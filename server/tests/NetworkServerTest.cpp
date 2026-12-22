#include "NetworkServer.hpp"

#include "InfobaseRegistry.hpp"
#include "InfobaseTest.hpp"
#include "TestCertificate.hpp"
#include <platform/client/ServerConnection.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/PlatformUser.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/protocol/MessageChannel.hpp>
#include <platform/protocol/Protocol.hpp>

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/read.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/asio/write.hpp>
#include <boost/system/error_code.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using platform::client::ConnectionError;
using platform::client::ServerConnection;
using platform::client::ServerError;
using platform::client::User;
using platform::kernel::FieldType;
using platform::kernel::kAdministratorUserId;
using platform::kernel::PlatformUser;
using platform::kernel::Record;
using platform::kernel::Schema;
using platform::kernel::Uuid;
using platform::protocol::ErrorCode;
using platform::protocol::FetchItem;
using platform::protocol::FetchResult;
using platform::protocol::FetchStatus;
using platform::server::DataLossPolicy;
using platform::server::InfobaseManager;
using platform::server::InfobaseRegistry;
using platform::server::InfobaseState;
using platform::server::NetworkServer;
using platform::server::NetworkTimeouts;
using platform::server::OpenedInfobases;
using platform::server::test::InfobaseTest;
using platform::server::test::TestCertificate;
using platform::storage::DatabaseEngine;
using platform::storage::DatabaseServer;

namespace {

namespace asio = boost::asio;

// Сервер на свободном порту 127.0.0.1.
class RunningServer {
public:
    explicit RunningServer(InfobaseManager manager, OpenedInfobases opened = {},
                           NetworkTimeouts timeouts = {})
        : manager_(std::move(manager)),
          registry_(manager_, 1, std::move(opened.infobases), [](const std::string&) {}),
          server_(
              {"127.0.0.1", 0, certificate_.certificateFile(), certificate_.keyFile()}, registry_,
              manager_.configuration(), [](const std::string&) {}, timeouts) {
        server_.start();
    }

    std::uint16_t port() const { return server_.port(); }
    platform::client::ServerAddress address() const {
        return {"127.0.0.1", port(), certificate_.certificateFile()};
    }

private:
    TestCertificate certificate_;
    InfobaseManager manager_;
    InfobaseRegistry registry_;
    NetworkServer server_;
};

ErrorCode refusal(const std::function<void()>& call) {
    try {
        call();
    } catch (const ServerError& error) {
        return error.code();
    }
    return ErrorCode::Unspecified;
}

} // namespace

TEST_F(InfobaseTest, ClientChoosesInfobase) {
    InfobaseManager databases = manager(firstVersion());
    databases.create(name_);
    OpenedInfobases opened = databases.openAll(1);
    ASSERT_EQ(opened.infobases.size(), 1U);
    const RunningServer server(manager(firstVersion()), std::move(opened));

    ServerConnection connection(server.address());
    EXPECT_EQ(connection.serverInfo().platformVersion, platform::kernel::version());
    // После отказа можно попробовать ещё раз на том же соединении.
    EXPECT_EQ(refusal([&] { connection.openInfobase("no_such_base", firstVersion()); }),
              ErrorCode::InfobaseNotFound);
    const Schema other = productSchema({{"title", FieldType::text()}});
    EXPECT_EQ(refusal([&] { connection.openInfobase(name_, other); }), ErrorCode::SchemaMismatch);
    EXPECT_NO_THROW(connection.openInfobase(name_, firstVersion()));
    EXPECT_NO_THROW(connection.ping());
    EXPECT_EQ(refusal([&] { connection.openInfobase(name_, firstVersion()); }),
              ErrorCode::BadRequest);

    ServerConnection second(server.address());
    EXPECT_NO_THROW(second.openInfobase(name_, firstVersion()));
}

// Закрытая база открывается без перезапуска сервера, когда администратор её обновил (D-072).
TEST_F(InfobaseTest, ClosedInfobaseOpensAfterUpdate) {
    manager(firstVersion()).create(name_);
    const Schema next = productSchema({{"title", FieldType::text()},
                                       {"price", FieldType::decimal(15, 2)},
                                       {"note", FieldType::text()}});
    OpenedInfobases opened = manager(next).openAll(1);
    ASSERT_TRUE(opened.infobases.empty());
    const RunningServer server(manager(next), std::move(opened));

    ServerConnection connection(server.address());
    EXPECT_EQ(refusal([&] { connection.openInfobase(name_, next); }),
              ErrorCode::InfobaseNotUpdated);
    ASSERT_EQ(manager(next).update(name_, DataLossPolicy::Ask).state, InfobaseState::Ready);
    EXPECT_NO_THROW(connection.openInfobase(name_, next));
    // Теперь базу держит сервер.
    EXPECT_EQ(manager(next).update(name_, DataLossPolicy::Ask).state, InfobaseState::Busy);
}

// Неверный пароль удлиняет ожидание следующей попытки к той же учётной записи (D-065).
TEST_F(InfobaseTest, ClientLogsIn) {
    InfobaseManager databases = manager(firstVersion());
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    OpenedInfobases opened = databases.openAll(1);
    const RunningServer server(manager(firstVersion()), std::move(opened), {10s, 5min, 200ms});

    ServerConnection connection(server.address());
    EXPECT_EQ(refusal([&] { connection.login("admin", "секрет"); }), ErrorCode::BadRequest);
    connection.openInfobase(name_, firstVersion());
    EXPECT_EQ(refusal([&] { connection.login("system", ""); }), ErrorCode::AuthFailed);
    EXPECT_EQ(refusal([&] { connection.login("nobody", "секрет"); }), ErrorCode::AuthFailed);
    EXPECT_EQ(refusal([&] { connection.login("admin", "неверный"); }), ErrorCode::AuthFailed);
    const auto started = std::chrono::steady_clock::now();
    EXPECT_EQ(refusal([&] { connection.login("ADMIN", "неверный"); }), ErrorCode::AuthFailed);
    EXPECT_GE(std::chrono::steady_clock::now() - started, 200ms);

    const User user = connection.login("Admin", "секрет");
    EXPECT_EQ(user.id, kAdministratorUserId);
    EXPECT_EQ(user.name, "Администратор");
    EXPECT_EQ(refusal([&] { connection.login("admin", "секрет"); }), ErrorCode::BadRequest);
    EXPECT_NO_THROW(connection.ping());
}

TEST_F(InfobaseTest, ClientFetches) {
    InfobaseManager databases = manager(firstVersion());
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    OpenedInfobases opened = databases.openAll(1);
    const RunningServer server(manager(firstVersion()), std::move(opened));

    ServerConnection connection(server.address());
    connection.openInfobase(name_, firstVersion());
    const FetchItem admin{std::string(PlatformUser::kRecordName), kAdministratorUserId};
    EXPECT_EQ(refusal([&] { connection.fetch({admin}); }), ErrorCode::BadRequest);
    connection.login("admin", "секрет");

    const std::vector<FetchResult> first =
        connection.fetch({admin, {admin.record, Uuid::generateV7()}});
    ASSERT_EQ(first.size(), 2U);
    ASSERT_EQ(first[0].status, FetchStatus::Changed);
    const Record user = Record::fromSnapshot(firstVersion().get(admin.record), *first[0].snapshot);
    EXPECT_EQ(user.get(PlatformUser::kName), "Администратор");
    EXPECT_EQ(first[1].status, FetchStatus::Missing);

    // Та же версия - без снимка, другая - снимок.
    const std::vector<FetchResult> second = connection.fetch(
        {{admin.record, admin.id, user.version()}, {admin.record, admin.id, user.version() + 1}});
    ASSERT_EQ(second.size(), 2U);
    EXPECT_EQ(second[0].status, FetchStatus::UpToDate);
    EXPECT_FALSE(second[0].snapshot);
    EXPECT_EQ(second[1].status, FetchStatus::Changed);
    EXPECT_TRUE(connection.fetch({}).empty());

    EXPECT_EQ(refusal([&] { connection.fetch({{"nothing", admin.id}}); }), ErrorCode::BadRequest);
    const std::vector<FetchItem> tooMany(platform::protocol::kMaxFetchItems + 1, admin);
    EXPECT_EQ(refusal([&] { connection.fetch(tooMany); }), ErrorCode::BadRequest);
    EXPECT_NO_THROW(connection.ping());
}

TEST(NetworkServer, ClosesWrongConnections) {
    const auto manager = [] {
        return InfobaseManager(
            DatabaseServer::create(DatabaseEngine::PostgreSql, "host=/nonexistent"),
            {platform::kernel::SchemaBuilder().build(), {}});
    };
    // Клиент не доверяет чужому сертификату.
    const RunningServer server(manager());
    const TestCertificate stranger;
    EXPECT_THROW(ServerConnection({"127.0.0.1", server.port(), stranger.certificateFile()}),
                 ConnectionError);
    // Текст ошибки СУБД клиенту не уходит.
    ServerConnection connection(server.address());
    EXPECT_EQ(refusal([&] {
                  connection.openInfobase("demo", platform::kernel::SchemaBuilder().build());
              }),
              ErrorCode::Internal);

    // Сервер закрывает соединение: true, если это случилось без ответа.
    const auto closedAfter = [](std::uint16_t port, const std::string& bytes) {
        asio::io_context context;
        asio::ssl::context tls(asio::ssl::context::tls_client);
        asio::ssl::stream<asio::ip::tcp::socket> stream(context, tls);
        stream.lowest_layer().connect({asio::ip::make_address("127.0.0.1"), port});
        stream.handshake(asio::ssl::stream_base::client);
        if (!bytes.empty()) {
            asio::write(stream, asio::buffer(bytes));
        }
        char answer = 0;
        boost::system::error_code error;
        asio::read(stream, asio::buffer(&answer, 1), error);
        return static_cast<bool>(error);
    };
    // Длина больше предела, испорченное сообщение.
    EXPECT_TRUE(closedAfter(server.port(), std::string("\x7F\xFF\xFF\xFF", 4)));
    EXPECT_TRUE(closedAfter(server.port(), std::string("\x00\x00\x00\x02\xFF\xFF", 6)));
    // Клиент молчит: срок Handshake.
    const RunningServer impatient(manager(), {}, {500ms, 500ms});
    EXPECT_TRUE(closedAfter(impatient.port(), ""));
}
