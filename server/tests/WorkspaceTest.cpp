#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include <platform/client/TaskQueue.hpp>
#include <platform/client/Workspace.hpp>
#include <platform/kernel/Decimal.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/Value.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using platform::client::Choice;
using platform::client::CommitConflict;
using platform::client::ConflictAction;
using platform::client::Difference;
using platform::client::RecordKey;
using platform::client::RecordMissing;
using platform::client::Result;
using platform::client::ServerAddress;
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
using platform::protocol::SavedRecord;
using platform::server::InfobaseManager;
using platform::server::OpenedInfobases;
using platform::server::test::InfobaseTest;
using platform::server::test::RunningServer;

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
        : workspace(address, infobase, schema, queue.executor(), {}) {
        waitReply<User>(queue,
                        [this](const auto& done) { workspace.login("admin", "секрет", done); });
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
