#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "SameSchema.hpp"
#include <platform/client/AsyncConnection.hpp>
#include <platform/client/ServerConnection.hpp>
#include <platform/client/TaskQueue.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using platform::client::AsyncConnection;
using platform::client::CommitConflict;
using platform::client::ConnectionEvents;
using platform::client::OpenedInfobase;
using platform::client::Result;
using platform::client::ServerConnection;
using platform::client::ServerError;
using platform::client::TaskQueue;
using platform::client::Traffic;
using platform::client::User;
using platform::client::waitReply;
using platform::client::test::sameSchema;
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

namespace {

Schema emptySchema() {
    return platform::kernel::SchemaBuilder().build();
}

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

    try {
        AsyncConnection stranger(server.address(), queue.executor(), {});
        waitReply<OpenedInfobase>(queue, [&](auto done) {
            stranger.openInfobase(name_, sameSchema(emptySchema()), done);
        });
        ADD_FAILURE() << "отказа нет";
    } catch (const ServerError& error) {
        EXPECT_EQ(error.code(), ErrorCode::SchemaMismatch);
    }
    const OpenedInfobase opening = waitReply<OpenedInfobase>(
        queue, [&](auto done) { client.openInfobase(name_, sameSchema(schema), done); });
    {
        // Пока база открыта, её номер у всех один.
        AsyncConnection other(server.address(), queue.executor(), {});
        const OpenedInfobase same = waitReply<OpenedInfobase>(
            queue, [&](auto done) { other.openInfobase(name_, sameSchema(schema), done); });
        EXPECT_EQ(opening.opening, same.opening);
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
        author.openInfobase(name_, sameSchema(schema));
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
