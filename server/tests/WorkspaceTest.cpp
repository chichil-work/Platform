#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "TestProxy.hpp"
#include <platform/client/TaskQueue.hpp>
#include <platform/client/Workspace.hpp>
#include <platform/kernel/Decimal.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/Value.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using platform::client::Choice;
using platform::client::CommitConflict;
using platform::client::ConflictAction;
using platform::client::Difference;
using platform::client::RecordKey;
using platform::client::RecordMissing;
using platform::client::RecordUpdate;
using platform::client::Result;
using platform::client::ServerAddress;
using platform::client::ServerError;
using platform::client::TaskQueue;
using platform::client::User;
using platform::client::waitReply;
using platform::client::Workspace;
using platform::client::WorkspaceError;
using platform::kernel::Decimal;
using platform::kernel::Record;
using platform::kernel::Schema;
using platform::kernel::Uuid;
using platform::kernel::Value;
using platform::protocol::ErrorCode;
using platform::protocol::SavedRecord;
using platform::server::InfobaseManager;
using platform::server::OpenedInfobases;
using platform::server::test::InfobaseTest;
using platform::server::test::RunningServer;
using platform::server::test::TestProxy;

namespace {

Value text(const std::string& value) {
    return Value(value);
}

Value price(std::int64_t whole) {
    return Value(Decimal(whole * 100, 2));
}

// Рабочее место, каждый вызов которого ждёт ответа.
class Desk {
public:
    Desk(const ServerAddress& address, const std::string& infobase, const Schema& schema)
        : workspace(address, infobase, schema, queue.executor(),
                    {.updated = [this](const RecordKey& key,
                                       RecordUpdate update) { updates.emplace_back(key, update); },
                     .restored = [this] { ++restored; },
                     .refused = [this](const ServerError& error) { refusal = error.code(); }}) {
        login("секрет");
    }

    void login(const std::string& password) {
        waitReply<User>(queue,
                        [&](const auto& done) { workspace.login("admin", password, done); });
    }
    bool waitUntil(const std::function<bool()>& done) { return queue.runUntil(done, 30s); }
    // Ждёт события об этой записи.
    bool waitUpdate(const RecordKey& key, RecordUpdate update) {
        const std::pair<RecordKey, RecordUpdate> expected{key, update};
        const bool heard = waitUntil(
            [&] { return std::find(updates.begin(), updates.end(), expected) != updates.end(); });
        updates.clear();
        return heard;
    }

    void open(const RecordKey& key) {
        waitReply<void>(queue, [&](const auto& done) { workspace.open(key, done); });
    }
    void set(const RecordKey& key, const std::string& field, const Value& value) {
        workspace.edit(key, [&](Record& record) { record.set(field, value); });
    }
    // Новая версия.
    std::int64_t save(const RecordKey& key) {
        return waitReply<SavedRecord>(queue, [&](const auto& done) { workspace.save(key, done); })
            .version;
    }
    std::vector<Difference> resolve(const RecordKey& key, ConflictAction action) {
        return waitReply<std::vector<Difference>>(
            queue, [&](const auto& done) { workspace.resolve(key, action, done); });
    }
    // Байты, которые пришли, пока запись открывали.
    std::uint64_t receivedByOpen(const RecordKey& key) {
        const std::uint64_t before = workspace.traffic().received;
        open(key);
        return workspace.traffic().received - before;
    }

    std::vector<std::pair<RecordKey, RecordUpdate>> updates;
    int restored = 0;
    ErrorCode refusal = ErrorCode::Unspecified;
    TaskQueue queue;
    Workspace workspace;
};

} // namespace

// Кэш, сохранение и три действия при конфликте (D-094, D-096). Какие правки совпали, решает
// compareEdits, его проверяет RecordEditsTest.
TEST_F(InfobaseTest, WorkspaceResolvesConflicts) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    OpenedInfobases opened = databases.openAll(1);
    const RunningServer server(manager(schema), std::move(opened));

    Desk author(server.address(), name_, schema);
    Desk desk(server.address(), name_, schema);
    Workspace& workspace = desk.workspace;

    const RecordKey key = author.workspace.create("trade_product");
    author.set(key, "title", text(std::string(20'000, 'a')));
    author.set(key, "price", price(1));
    ASSERT_EQ(author.save(key), 1);
    {
        SCOPED_TRACE("повторное открытие не загружает запись заново");
        EXPECT_GT(desk.receivedByOpen(key), 20'000U);
        workspace.close(key);
        EXPECT_TRUE(workspace.opened().empty());
        EXPECT_LT(desk.receivedByOpen(key), 2'000U);
        EXPECT_EQ(workspace.record(key).get("price"), price(1));

        author.set(key, "price", price(2));
        EXPECT_EQ(author.save(key), 2);
        desk.open(key);
        EXPECT_EQ(workspace.record(key).get("price"), price(2));
        EXPECT_EQ(workspace.opened(), std::vector<RecordKey>{key});
    }
    {
        SCOPED_TRACE("пока запись ждёт сервера, она закрыта для правки");
        desk.set(key, "price", price(3));
        bool saved = false;
        workspace.save(key, [&saved](Result<SavedRecord> result) {
            EXPECT_EQ(result.get().version, 3);
            saved = true;
        });
        EXPECT_THROW(desk.set(key, "price", price(4)), WorkspaceError);
        EXPECT_THROW(workspace.close(key), WorkspaceError);
        EXPECT_TRUE(desk.queue.runUntil([&saved] { return saved; }, 30s));
        EXPECT_FALSE(workspace.isModified(key));
    }
    {
        SCOPED_TRACE("перенести мои правки");
        author.open(key);
        author.set(key, "title", text("Гайка"));
        EXPECT_EQ(author.save(key), 4);
        desk.set(key, "title", text("Болт"));
        desk.set(key, "price", price(5));
        EXPECT_THROW(desk.save(key), CommitConflict);

        std::vector<Difference> differences = desk.resolve(key, ConflictAction::Carry);
        ASSERT_EQ(differences.size(), 2U);
        EXPECT_EQ(differences[0].edit.field, "title");
        EXPECT_EQ(differences[0].choice, Choice::Undecided);
        EXPECT_EQ(differences[1].choice, Choice::Mine);
        EXPECT_EQ(workspace.record(key).get("title"), text("Гайка"));
        EXPECT_EQ(workspace.record(key).get("price"), price(5));
        EXPECT_TRUE(workspace.isModified(key));
        EXPECT_THROW(desk.save(key), WorkspaceError);
        EXPECT_THROW(desk.set(key, "price", price(6)), WorkspaceError);

        // Пока пользователь выбирал, запись изменили ещё раз: выбор начинается заново.
        author.set(key, "price", price(7));
        EXPECT_EQ(author.save(key), 5);
        differences = desk.resolve(key, ConflictAction::Carry);
        ASSERT_EQ(differences.size(), 2U);
        EXPECT_EQ(differences[1].choice, Choice::Undecided);
        workspace.choose(key, 0, Choice::Mine);
        EXPECT_EQ(workspace.differences(key).size(), 2U);
        workspace.choose(key, 1, Choice::Theirs);
        EXPECT_TRUE(workspace.differences(key).empty());
        EXPECT_EQ(workspace.record(key).get("title"), text("Болт"));
        EXPECT_EQ(workspace.record(key).get("price"), price(7));
        EXPECT_EQ(desk.save(key), 6);
    }
    {
        SCOPED_TRACE("сравнить");
        author.open(key);
        author.set(key, "title", text("Шайба"));
        EXPECT_EQ(author.save(key), 7);
        desk.set(key, "price", price(8));
        const std::vector<Difference> differences = desk.resolve(key, ConflictAction::Compare);
        ASSERT_EQ(differences.size(), 1U);
        // Правки не совпали, но решает всё равно пользователь.
        EXPECT_EQ(differences[0].choice, Choice::Undecided);
        workspace.choose(key, 0, Choice::Theirs);
        EXPECT_FALSE(workspace.isModified(key));
        EXPECT_EQ(workspace.record(key).version(), 7);
    }
    {
        SCOPED_TRACE("открыть заново");
        desk.set(key, "title", text("Винт"));
        EXPECT_TRUE(desk.resolve(key, ConflictAction::Reload).empty());
        EXPECT_FALSE(workspace.isModified(key));
        EXPECT_EQ(workspace.record(key).get("title"), text("Шайба"));
    }
    {
        SCOPED_TRACE("записи на сервере нет");
        const RecordKey unknown{"trade_product", Uuid::generateV7()};
        EXPECT_THROW(desk.open(unknown), RecordMissing);
        const RecordKey created = workspace.create("trade_product");
        EXPECT_THROW(desk.resolve(created, ConflictAction::Reload), WorkspaceError);
        EXPECT_EQ(workspace.opened(), (std::vector<RecordKey>{key, created}));
    }
}

// После обрыва рабочее место подключается само и продолжает с того же места (D-093), а открытые
// записи следуют за сервером (D-085).
TEST_F(InfobaseTest, WorkspaceRestoresConnection) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    auto server = std::make_unique<RunningServer>(manager(schema));
    TestProxy proxy(server->port());

    Desk desk(proxy.address(server->address()), name_, schema);
    Workspace& workspace = desk.workspace;
    const auto create = [&desk](const std::string& title) {
        const RecordKey key = desk.workspace.create("trade_product");
        desk.set(key, "title", text(title));
        EXPECT_EQ(desk.save(key), 1);
        return key;
    };
    const RecordKey bolt = create("Болт");
    const RecordKey nut = create("Гайка");
    const RecordKey washer = create("Шайба");
    const auto where = [](const RecordKey& key) {
        return " WHERE id = '" + key.id.toString() + "'";
    };
    const auto stored = [&](const std::string& column, const RecordKey& key) {
        return query(name_, "SELECT " + column + " FROM trade_product" + where(key));
    };
    {
        SCOPED_TRACE("открытые записи следуют за сервером");
        Desk author(server->address(), name_, schema);
        author.open(bolt);
        author.open(nut);
        desk.set(nut, "price", price(1));
        author.set(bolt, "price", price(2));
        EXPECT_EQ(author.save(bolt), 2);
        EXPECT_TRUE(desk.waitUpdate(bolt, RecordUpdate::Refreshed));
        EXPECT_EQ(workspace.record(bolt).get("price"), price(2));

        author.set(nut, "title", text("Гайка М8"));
        EXPECT_EQ(author.save(nut), 2);
        EXPECT_TRUE(desk.waitUpdate(nut, RecordUpdate::Outdated));
        EXPECT_EQ(workspace.record(nut).get("price"), price(1));
        EXPECT_THROW(desk.save(nut), WorkspaceError);
        desk.resolve(nut, ConflictAction::Carry);
        EXPECT_FALSE(workspace.isOutdated(nut));
        EXPECT_EQ(desk.save(nut), 3);
    }
    {
        SCOPED_TRACE("пакет сохранён, а ответ не дошёл");
        desk.set(bolt, "price", price(3));
        proxy.dropReplies();
        std::int64_t version = 0;
        workspace.save(bolt, [&version](Result<SavedRecord> saved) {
            EXPECT_NO_THROW(version = saved.get().version);
        });
        const auto deadline = std::chrono::steady_clock::now() + 30s;
        while (stored("version", bolt) != "3" && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
        }
        proxy.cut();
        EXPECT_TRUE(desk.waitUntil([&desk] { return desk.restored == 1; }));
        EXPECT_EQ(version, 3);
        EXPECT_EQ(stored("version", bolt), "3");
        EXPECT_FALSE(workspace.isModified(bolt));
        EXPECT_TRUE(desk.updates.empty());
    }
    {
        SCOPED_TRACE("сервер перезапущен посреди правки");
        desk.set(bolt, "price", price(4));
        desk.set(nut, "price", price(5));
        const auto certificate = server->certificate();
        server.reset();
        // Как после восстановления копии: версия та же, а данные другие.
        execute(name_, "UPDATE trade_product SET title = 'Гайка М10'" + where(nut));
        execute(name_, "UPDATE trade_product SET title = 'Шайба М10'" + where(washer));
        EXPECT_TRUE(desk.waitUntil([&workspace] { return !workspace.isOnline(); }));
        EXPECT_THROW(desk.save(bolt), WorkspaceError);
        server = std::make_unique<RunningServer>(manager(schema), OpenedInfobases{},
                                                 platform::server::NetworkTimeouts{}, nullptr,
                                                 certificate);
        proxy.connectTo(server->port());
        EXPECT_TRUE(desk.waitUntil([&desk] { return desk.restored == 2; }));

        EXPECT_FALSE(workspace.isOutdated(bolt));
        EXPECT_EQ(desk.save(bolt), 4);
        EXPECT_TRUE(workspace.isOutdated(nut));
        EXPECT_EQ(workspace.record(nut).get("price"), price(5));
        EXPECT_EQ(workspace.record(washer).get("title"), text("Шайба М10"));
    }
    {
        SCOPED_TRACE("пароль сменили");
        databases.setPassword(name_, "admin", "другой");
        proxy.cut();
        EXPECT_TRUE(desk.waitUntil([&desk] { return desk.refusal == ErrorCode::AuthFailed; }));
        EXPECT_THROW(desk.login("секрет"), ServerError);
        desk.login("другой");
        EXPECT_TRUE(workspace.isModified(nut));
        desk.resolve(nut, ConflictAction::Carry);
        EXPECT_EQ(desk.save(nut), 4);
        EXPECT_EQ(stored("title", nut), "Гайка М10");
    }
}
