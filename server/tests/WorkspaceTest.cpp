#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "SameSchema.hpp"
#include "SampleModules.hpp"
#include "TestFolder.hpp"
#include "TestProxy.hpp"
#include <platform/client/ServerConnection.hpp>
#include <platform/client/TaskQueue.hpp>
#include <platform/client/Workspace.hpp>
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Decimal.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/Value.hpp>
#include <platform/protocol/Protocol.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using platform::client::Choice;
using platform::client::CommitConflict;
using platform::client::CommitInvalid;
using platform::client::ConflictAction;
using platform::client::Difference;
using platform::client::FormUpdate;
using platform::client::PostponeConflict;
using platform::client::RecordKey;
using platform::client::RecordMissing;
using platform::client::RecordUpdate;
using platform::client::Result;
using platform::client::ResumedRecord;
using platform::client::ServerAddress;
using platform::client::ServerConnection;
using platform::client::ServerError;
using platform::client::TaskQueue;
using platform::client::User;
using platform::client::waitReply;
using platform::client::Workspace;
using platform::client::WorkspaceError;
using platform::client::test::sameSchema;
using platform::client::test::TestFolder;
using platform::kernel::Commit;
using platform::kernel::Comparison;
using platform::kernel::Decimal;
using platform::kernel::FieldType;
using platform::kernel::ListPage;
using platform::kernel::ListQuery;
using platform::kernel::ListRow;
using platform::kernel::Record;
using platform::kernel::Schema;
using platform::kernel::Uuid;
using platform::kernel::Value;
using platform::protocol::ErrorCode;
using platform::protocol::Form;
using platform::protocol::FormChanges;
using platform::protocol::FormKind;
using platform::protocol::SavedRecord;
using platform::server::configurationOf;
using platform::server::DataLossPolicy;
using platform::server::InfobaseManager;
using platform::server::InfobaseState;
using platform::server::OpenedInfobases;
using platform::server::test::InfobaseTest;
using platform::server::test::RunningServer;
using platform::server::test::sampleModules;
using platform::server::test::TestProxy;

namespace {

Value text(const std::string& value) {
    return Value(value);
}

Value price(std::int64_t whole) {
    return Value(Decimal(whole * 100, 2));
}

// Файлы черновиков, кроме негодных.
std::vector<std::filesystem::path> draftsIn(const TestFolder& folder) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder.path())) {
        if (entry.path().extension() == ".draft" &&
            entry.path().parent_path().filename() != "rejected") {
            files.push_back(entry.path());
        }
    }
    return files;
}

// Рабочее место, каждый вызов которого ждёт ответа.
class Desk {
public:
    Desk(const ServerAddress& address, const std::string& infobase, const Schema& schema,
         const std::filesystem::path& drafts = {}, const std::string& user = "admin")
        : workspace(address, infobase, sameSchema(schema), drafts, queue.executor(),
                    {.updated = [this](const RecordKey& key,
                                       RecordUpdate update) { updates.emplace_back(key, update); },
                     .formUpdated = [this](const RecordKey& key,
                                           FormUpdate update) { forms.emplace_back(key, update); },
                     .formsLimited = [this](std::size_t count) { unshared = count; },
                     .listsChanged = [this] { ++listsChanged; },
                     .restored = [this] { ++restored; },
                     .refused = [this](const ServerError& error) { refusal = error.code(); }}),
          user_(user) {
        login("секрет");
    }

    void login(const std::string& password) {
        waitReply<User>(queue, [&](const auto& done) { workspace.login(user_, password, done); });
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
    bool waitForm(const RecordKey& key, FormUpdate update) {
        const std::pair<RecordKey, FormUpdate> expected{key, update};
        const bool heard = waitUntil(
            [&] { return std::find(forms.begin(), forms.end(), expected) != forms.end(); });
        forms.clear();
        return heard;
    }

    void open(const RecordKey& key) {
        waitReply<void>(queue, [&](const auto& done) { workspace.open(key, done); });
        waitShared();
    }
    void close(const RecordKey& key) {
        workspace.close(key);
        waitShared();
    }
    void set(const RecordKey& key, const std::string& field, const Value& value) {
        workspace.edit(key, [&](Record& record) { record.set(field, value); });
    }
    // Новая версия.
    std::int64_t save(const RecordKey& key) {
        const SavedRecord saved =
            waitReply<SavedRecord>(queue, [&](const auto& done) { workspace.save(key, done); });
        waitShared();
        return saved.version;
    }
    std::vector<Difference> resolve(const RecordKey& key, ConflictAction action) {
        return waitReply<std::vector<Difference>>(
            queue, [&](const auto& done) { workspace.resolve(key, action, done); });
    }
    ListPage list(const ListQuery& query) {
        return waitReply<ListPage>(queue, [&](const auto& done) { workspace.list(query, done); });
    }
    void openList(const std::string& record) {
        workspace.openList(record);
        waitShared();
    }
    void closeList(const std::string& record) {
        workspace.closeList(record);
        waitShared();
    }
    bool waitLists(const std::vector<std::string>& lists) {
        return waitUntil([&] { return workspace.lists() == lists; });
    }
    void postpone(const RecordKey& key, const std::optional<Uuid>& replaces = {}) {
        waitReply<void>(queue, [&](const auto& done) { workspace.postpone(key, replaces, done); });
        waitShared();
    }
    // Открывает единственную отложенную запись.
    RecordKey resume() {
        const Uuid id = workspace.postponed().at(0).id;
        const ResumedRecord resumed =
            waitReply<ResumedRecord>(queue, [&](const auto& done) { workspace.resume(id, done); });
        waitShared();
        EXPECT_TRUE(resumed.lost.empty());
        return resumed.key;
    }
    void drop(const Uuid& id) {
        workspace.dropPostponed(id);
        waitShared();
    }
    bool waitPostponed(std::size_t count) {
        return waitUntil([&] { return workspace.postponed().size() == count; });
    }
    // Байты, которые пришли, пока запись открывали.
    std::uint64_t receivedByOpen(const RecordKey& key) {
        const std::uint64_t before = workspace.traffic().received;
        open(key);
        return workspace.traffic().received - before;
    }

    std::vector<std::pair<RecordKey, RecordUpdate>> updates;
    std::vector<std::pair<RecordKey, FormUpdate>> forms;
    int restored = 0;
    int listsChanged = 0;
    std::size_t unshared = 0;
    ErrorCode refusal = ErrorCode::Unspecified;
    TaskQueue queue;
    Workspace workspace;

private:
    // Сервер узнал, что здесь открыли и закрыли: дальше об этом узнают другие рабочие места.
    void waitShared() {
        EXPECT_TRUE(waitUntil([this] { return !workspace.isSharing(); }));
    }

    const std::string user_;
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
    {
        SCOPED_TRACE("у базы другие модули");
        const auto certificate = server->certificate();
        server.reset();
        const Schema other = productSchema({{"title", FieldType::text()}});
        ASSERT_EQ(manager(other).update(name_, DataLossPolicy::Allow).state, InfobaseState::Ready);
        server = std::make_unique<RunningServer>(manager(other), OpenedInfobases{},
                                                 platform::server::NetworkTimeouts{}, nullptr,
                                                 certificate);
        proxy.connectTo(server->port());
        EXPECT_TRUE(desk.waitUntil([&desk] { return desk.refusal == ErrorCode::SchemaMismatch; }));
    }
}

// Несохранённое переживает выход и сбой программы (D-092): черновики пишутся сами, прочитать их
// может только следующая программа того же пользователя после входа.
TEST_F(InfobaseTest, WorkspaceKeepsDrafts) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    databases.setPassword(name_, "user", "секрет");
    const RunningServer server(manager(schema));
    TestProxy proxy(server.port());
    const TestFolder folder;
    const auto start = [&](const std::string& user = "admin") {
        return std::make_unique<Desk>(proxy.address(server.address()), name_, schema, folder.path(),
                                      user);
    };
    const auto version = [&](const RecordKey& key) {
        return query(name_, "SELECT coalesce(max(version), 0) FROM trade_product WHERE id = '" +
                                key.id.toString() + "'");
    };
    using Keys = std::vector<RecordKey>;

    std::unique_ptr<Desk> desk = start();
    const RecordKey bolt = desk->workspace.create("trade_product");
    desk->set(bolt, "title", text("Болт"));
    EXPECT_EQ(desk->save(bolt), 1);
    EXPECT_TRUE(draftsIn(folder).empty());
    desk->set(bolt, "price", price(2));
    const RecordKey nut = desk->workspace.create("trade_product");
    desk->set(nut, "title", text("Гайка М8"));
    {
        SCOPED_TRACE("черновики пишутся сами");
        EXPECT_TRUE(desk->waitUntil([&folder] { return draftsIn(folder).size() == 2; }));
    }
    {
        SCOPED_TRACE("черновики работающей программы и другого пользователя не открываются");
        EXPECT_TRUE(start()->workspace.opened().empty());
        EXPECT_TRUE(start("user")->workspace.opened().empty());
    }
    {
        SCOPED_TRACE("программа не дождалась ответа на пакет");
        proxy.dropReplies();
        desk->workspace.save(bolt, [](Result<SavedRecord>) { ADD_FAILURE(); });
        const auto deadline = std::chrono::steady_clock::now() + 30s;
        while (version(bolt) != "2" && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
        }
        desk.reset();
        proxy.cut();

        EXPECT_TRUE(start("user")->workspace.opened().empty());
        desk = start();
        EXPECT_EQ(desk->workspace.recovered().saved, Keys{bolt});
        EXPECT_EQ(desk->workspace.recovered().edited, Keys{nut});
        EXPECT_TRUE(desk->workspace.recovered().problems.empty());
        EXPECT_FALSE(desk->workspace.isModified(bolt));
        EXPECT_EQ(desk->workspace.record(bolt).get("price"), price(2));
        EXPECT_EQ(version(bolt), "2");
        EXPECT_EQ(desk->workspace.record(nut).get("title"), text("Гайка М8"));
        EXPECT_EQ(desk->save(nut), 1);
        EXPECT_TRUE(draftsIn(folder).empty());
    }
    {
        SCOPED_TRACE("запись изменили, пока программа не работала");
        // Последнюю секунду правок записывает выход.
        desk->set(bolt, "price", price(3));
        desk.reset();
        Desk author(server.address(), name_, schema);
        author.open(bolt);
        author.set(bolt, "title", text("Болт М10"));
        EXPECT_EQ(author.save(bolt), 3);

        desk = start();
        EXPECT_EQ(desk->workspace.recovered().edited, Keys{bolt});
        EXPECT_TRUE(desk->workspace.isOutdated(bolt));
        desk->resolve(bolt, ConflictAction::Carry);
        EXPECT_EQ(desk->save(bolt), 4);
        EXPECT_EQ(desk->workspace.record(bolt).get("title"), text("Болт М10"));
        EXPECT_EQ(desk->workspace.record(bolt).get("price"), price(3));
    }
    {
        SCOPED_TRACE("одну запись правили две программы");
        std::unique_ptr<Desk> second = start();
        second->open(bolt);
        second->set(bolt, "price", price(5));
        desk->set(bolt, "price", price(6));
        desk.reset();
        second.reset();

        desk = start();
        EXPECT_EQ(desk->workspace.recovered().edited, Keys{bolt});
        EXPECT_EQ(desk->workspace.recovered().problems.size(), 1U);
        const Value first = desk->workspace.record(bolt).get("price");
        // Закрытая запись черновика не оставляет, второй черновик ждёт своей очереди.
        desk->workspace.close(bolt);
        EXPECT_EQ(draftsIn(folder).size(), 1U);
        desk.reset();
        desk = start();
        EXPECT_EQ(desk->workspace.recovered().edited, Keys{bolt});
        EXPECT_TRUE(desk->workspace.recovered().problems.empty());
        EXPECT_NE(desk->workspace.record(bolt).get("price"), first);
    }
    {
        SCOPED_TRACE("файл повреждён");
        desk.reset();
        const std::vector<std::filesystem::path> files = draftsIn(folder);
        ASSERT_EQ(files.size(), 1U);
        std::filesystem::resize_file(files.front(), std::filesystem::file_size(files.front()) - 1);
        desk = start();
        EXPECT_TRUE(desk->workspace.opened().empty());
        EXPECT_EQ(desk->workspace.recovered().problems.size(), 1U);
        desk.reset();
        EXPECT_TRUE(start()->workspace.recovered().problems.empty());
    }
}

// Открытое - одно на всех устройствах пользователя и переживает перезапуск сервера, а правки у
// каждого устройства свои (D-090, D-095).
TEST_F(InfobaseTest, DevicesShareWorkspace) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    databases.setPassword(name_, "user", "секрет");
    auto server = std::make_unique<RunningServer>(manager(schema));
    TestProxy proxy(server->port());
    using Keys = std::vector<RecordKey>;

    Desk first(proxy.address(server->address()), name_, schema);
    auto second = std::make_unique<Desk>(server->address(), name_, schema);
    const auto create = [&first](const std::string& title) {
        const RecordKey key = first.workspace.create("trade_product");
        first.set(key, "title", text(title));
        EXPECT_EQ(first.save(key), 1);
        return key;
    };
    RecordKey bolt;
    {
        SCOPED_TRACE("открыли на одном устройстве");
        const Desk stranger(server->address(), name_, schema, {}, "user");
        const std::uint64_t before = stranger.workspace.traffic().received;
        // Новой записи до первого сохранения на других устройствах нет.
        first.workspace.create("trade_product");
        bolt = create("Болт");
        EXPECT_TRUE(second->waitForm(bolt, FormUpdate::Opened));
        EXPECT_EQ(second->workspace.elsewhere(), Keys{bolt});
        EXPECT_TRUE(second->workspace.opened().empty());
        EXPECT_EQ(stranger.workspace.traffic().received, before);

        second->open(bolt);
        EXPECT_TRUE(second->workspace.elsewhere().empty());
        EXPECT_EQ(second->workspace.record(bolt).get("title"), text("Болт"));
    }
    {
        SCOPED_TRACE("закрыли на одном устройстве");
        first.close(bolt);
        EXPECT_TRUE(second->waitForm(bolt, FormUpdate::Closed));
        EXPECT_TRUE(second->workspace.opened().empty());
        EXPECT_TRUE(second->workspace.elsewhere().empty());
    }
    {
        SCOPED_TRACE("запись с правками не закрывается вслед за другим устройством");
        first.open(bolt);
        EXPECT_TRUE(second->waitForm(bolt, FormUpdate::Opened));
        first.set(bolt, "price", price(2));
        // Закрыть можно и не загружая.
        second->close(bolt);
        EXPECT_TRUE(first.waitForm(bolt, FormUpdate::Kept));
        EXPECT_TRUE(first.workspace.isClosedElsewhere(bolt));
        EXPECT_EQ(first.save(bolt), 2);
        EXPECT_TRUE(first.workspace.isClosedElsewhere(bolt));
        first.open(bolt);
        EXPECT_FALSE(first.workspace.isClosedElsewhere(bolt));
        EXPECT_TRUE(second->waitForm(bolt, FormUpdate::Opened));
    }
    const RecordKey washer = create("Шайба");
    {
        SCOPED_TRACE("закрыли все сразу, кроме исключённых и записей с правками");
        EXPECT_TRUE(second->waitForm(washer, FormUpdate::Opened));
        second->open(bolt);
        EXPECT_TRUE(second->workspace.closeRecords({"trade_product"}).empty());
        second->set(bolt, "price", price(3));
        EXPECT_EQ(second->workspace.closeRecords({}), Keys{washer});
        EXPECT_EQ(second->workspace.opened(), Keys{bolt});
        EXPECT_TRUE(first.waitForm(washer, FormUpdate::Closed));
        EXPECT_FALSE(first.workspace.isClosedElsewhere(bolt));
        first.open(washer);
        EXPECT_TRUE(second->waitForm(washer, FormUpdate::Opened));
        second->set(bolt, "price", price(2));
        EXPECT_EQ(second->workspace.closeRecords({}), (Keys{bolt, washer}));
        // Остаётся только новая, несохранённая.
        EXPECT_TRUE(first.waitUntil([&first] { return first.workspace.opened().size() == 1; }));
        first.open(bolt);
        first.open(washer);
    }
    {
        SCOPED_TRACE("закрыли без связи, сервер перезапущен");
        second.reset();
        const auto certificate = server->certificate();
        server.reset();
        EXPECT_TRUE(first.waitUntil([&first] { return !first.workspace.isOnline(); }));
        first.workspace.close(bolt);
        server = std::make_unique<RunningServer>(manager(schema), OpenedInfobases{},
                                                 platform::server::NetworkTimeouts{}, nullptr,
                                                 certificate);
        proxy.connectTo(server->port());
        EXPECT_TRUE(first.waitUntil([&first] { return first.restored == 1; }));
        const Desk third(server->address(), name_, schema);
        EXPECT_EQ(third.workspace.elsewhere(), Keys{washer});
    }
    {
        SCOPED_TRACE("списки, права и предел");
        const auto connect = [&](const std::string& user) {
            auto connection = std::make_unique<ServerConnection>(server->address());
            connection->openInfobase(name_, sameSchema(schema));
            EXPECT_THROW(connection->changeForms({}), ServerError);
            connection->login(user, "секрет");
            return connection;
        };
        const Form card{FormKind::Record, "trade_product", washer.id};
        const Form list{FormKind::List, "trade_product"};
        const auto admin = connect("admin");
        // Повтор второй формы не создаёт.
        EXPECT_EQ(admin->changeForms({{}, {list, card}}).forms, (std::vector<Form>{card, list}));
        const Desk third(server->address(), name_, schema);
        EXPECT_EQ(third.workspace.elsewhere(), Keys{washer});
        EXPECT_EQ(admin->changeForms({{list}, {}}).forms, std::vector<Form>{card});
        EXPECT_THROW(admin->changeForms({{}, {{FormKind::List, "nothing"}}}), ServerError);
        // У пользователя нет права читать товары.
        EXPECT_TRUE(connect("user")->changeForms({{}, {card, list}}).forms.empty());

        execute(name_, "INSERT INTO trade_product (id, version, deleted, created_by, created_at, "
                       "updated_by, updated_at) SELECT ('00000000-0000-7000-8000-' || "
                       "lpad(n::text, 12, '0'))::uuid, 1, false, created_by, created_at, "
                       "updated_by, updated_at FROM trade_product, generate_series(100, 350) n "
                       "WHERE title = 'Шайба'");
        FormChanges many;
        for (int n = 100; n <= 350; ++n) {
            many.opened.push_back(
                {FormKind::Record, "trade_product",
                 Uuid::parse("00000000-0000-7000-8000-000000000" + std::to_string(n))});
        }
        EXPECT_EQ(admin->changeForms(many).forms.size(), platform::protocol::kMaxOpenForms);
        // Сверх предела запись открывается, но только здесь, и рабочее место предупреждает (D-135).
        Desk crowded(server->address(), name_, schema);
        const RecordKey extra{"trade_product", many.opened.back().id.value()};
        crowded.open(extra);
        EXPECT_EQ(crowded.workspace.opened(), Keys{extra});
        EXPECT_TRUE(crowded.waitUntil([&crowded] { return crowded.unshared == 1; }));
        crowded.close(extra);
        // Записей больше нет - нет и форм.
        execute(name_, "DELETE FROM trade_product WHERE title IS NULL");
        EXPECT_EQ(admin->changeForms({}).forms, std::vector<Form>{card});
    }
}

// Отложенное продолжают на любом устройстве, а видит его только автор (D-091, D-095).
TEST_F(InfobaseTest, PostponedRecordContinuesElsewhere) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    databases.setPassword(name_, "user", "секрет");
    const RunningServer server(manager(schema));
    TestProxy proxy(server.port());
    const TestFolder folder;
    using Keys = std::vector<RecordKey>;
    const auto count = [&] { return query(name_, "SELECT count(*) FROM platform__postponed"); };

    Desk first(proxy.address(server.address()), name_, schema);
    const auto start = [&] {
        return std::make_unique<Desk>(server.address(), name_, schema, folder.path());
    };
    std::unique_ptr<Desk> second = start();
    const RecordKey bolt = first.workspace.create("trade_product");
    first.set(bolt, "title", text("Болт"));
    ASSERT_EQ(first.save(bolt), 1);
    {
        SCOPED_TRACE("начали на одном устройстве, сохранили на другом");
        EXPECT_THROW(first.postpone(bolt), WorkspaceError);
        first.set(bolt, "price", price(2));
        first.postpone(bolt);
        EXPECT_TRUE(first.workspace.opened().empty());
        EXPECT_TRUE(second->waitPostponed(1));
        EXPECT_EQ(second->workspace.postponed(), first.workspace.postponed());
        EXPECT_EQ(query(name_, "SELECT version FROM trade_product"), "1");

        EXPECT_EQ(second->resume(), bolt);
        EXPECT_EQ(second->workspace.record(bolt).get("price"), price(2));
        EXPECT_FALSE(second->workspace.isOutdated(bolt));
        EXPECT_EQ(second->save(bolt), 2);
        EXPECT_TRUE(second->workspace.postponed().empty());
        EXPECT_TRUE(first.waitPostponed(0));
        EXPECT_EQ(count(), "0");
    }
    {
        SCOPED_TRACE("одну запись отложили два устройства, а потом её изменили");
        second->set(bolt, "price", price(3));
        second->postpone(bolt);
        first.open(bolt);
        first.set(bolt, "price", price(4));
        EXPECT_THROW(first.postpone(bolt), PostponeConflict);
        EXPECT_EQ(first.workspace.record(bolt).get("price"), price(4));
        first.postpone(bolt, first.workspace.postponed().at(0).id);
        EXPECT_EQ(count(), "1");

        second->open(bolt);
        second->set(bolt, "title", text("Болт М8"));
        EXPECT_EQ(second->save(bolt), 3);
        EXPECT_EQ(count(), "1");
        EXPECT_EQ(first.resume(), bolt);
        EXPECT_TRUE(first.workspace.isOutdated(bolt));
        first.resolve(bolt, ConflictAction::Carry);
        EXPECT_EQ(first.save(bolt), 4);
        EXPECT_EQ(first.workspace.record(bolt).get("title"), text("Болт М8"));
        EXPECT_EQ(first.workspace.record(bolt).get("price"), price(4));
        EXPECT_TRUE(second->waitPostponed(0));
    }
    {
        SCOPED_TRACE("новую запись продолжили, вышли и сохранили после входа");
        const RecordKey nut = first.workspace.create("trade_product");
        first.set(nut, "price", price(5));
        first.postpone(nut);
        EXPECT_TRUE(second->waitPostponed(1));
        EXPECT_EQ(second->resume(), nut);
        second->set(nut, "title", text("Гайка"));
        second.reset();
        second = start();
        EXPECT_EQ(second->workspace.recovered().edited, Keys{nut});
        EXPECT_EQ(second->save(nut), 1);
        EXPECT_EQ(count(), "0");
        EXPECT_TRUE(first.waitPostponed(0));
    }
    {
        SCOPED_TRACE("отложено, а ответ не дошёл");
        first.set(bolt, "price", price(6));
        proxy.dropReplies();
        bool postponed = false;
        first.workspace.postpone(bolt, {}, [&postponed](Result<void> result) {
            EXPECT_NO_THROW(result.get());
            postponed = true;
        });
        const auto deadline = std::chrono::steady_clock::now() + 30s;
        while (count() != "1" && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
        }
        const std::string id = query(name_, "SELECT id FROM platform__postponed");
        proxy.cut();
        EXPECT_TRUE(first.waitUntil([&] { return postponed && first.workspace.isOnline(); }));
        EXPECT_EQ(count(), "1");
        ASSERT_EQ(first.workspace.postponed().size(), 1U);
        const Uuid kept = first.workspace.postponed().at(0).id;
        EXPECT_EQ(kept.toString(), id);

        EXPECT_TRUE(second->waitPostponed(1));
        second->drop(kept);
        EXPECT_THROW(second->drop(kept), WorkspaceError);
        EXPECT_TRUE(first.waitPostponed(0));
        EXPECT_EQ(count(), "0");
    }
    {
        SCOPED_TRACE("чужое отложенное не найти и не удалить");
        const auto connect = [&](const std::string& user) {
            auto connection = std::make_unique<ServerConnection>(server.address());
            connection->openInfobase(name_, sameSchema(schema));
            connection->login(user, "секрет");
            return connection;
        };
        first.open(bolt);
        first.set(bolt, "price", price(7));
        first.postpone(bolt);
        const Uuid id = first.workspace.postponed().at(0).id;
        const auto admin = connect("admin");
        EXPECT_TRUE(admin->fetchPostponed(id).has_value());
        execute(name_, "UPDATE platform__postponed SET user_id = '" +
                           platform::kernel::kRegularUserId.toString() + "'");
        EXPECT_FALSE(admin->fetchPostponed(id).has_value());
        EXPECT_TRUE(admin->changeForms({{}, {}, {id}}).postponed.empty());
        const Record washer = Record::create(schema.get("trade_product"));
        admin->commit({Uuid::generateV7(), {washer.collectChanges()}}, {id});
        EXPECT_EQ(count(), "1");

        // Право читать товары у автора забрали: отложенного не видно, но оно не пропало.
        const auto user = connect("user");
        EXPECT_FALSE(user->fetchPostponed(id).has_value());
        EXPECT_TRUE(user->changeForms({}).postponed.empty());
        platform::protocol::Draft draft;
        draft.changes = washer.collectChanges();
        EXPECT_THROW(user->postpone(Uuid::generateV7(), draft), ServerError);
        EXPECT_EQ(count(), "1");
    }
    {
        SCOPED_TRACE("предел");
        execute(name_, "INSERT INTO platform__postponed (id, user_id, record, record_id, "
                       "postponed_at, content) SELECT gen_random_uuid(), created_by, "
                       "'trade_product', gen_random_uuid(), now(), 'x' FROM trade_product, "
                       "generate_series(1, 200) WHERE title = 'Гайка'");
        first.open(bolt);
        first.set(bolt, "price", price(8));
        try {
            first.postpone(bolt);
            ADD_FAILURE();
        } catch (const ServerError& error) {
            EXPECT_EQ(error.code(), ErrorCode::LimitReached);
        }
        EXPECT_TRUE(first.workspace.isModified(bolt));
    }
}

// Список с сервера по частям (D-097, D-102) и открытые списки, одни на всех устройствах (D-095).
// Порядок, условия и неверные запросы проверяет RecordListTest.
TEST_F(InfobaseTest, WorkspaceReadsLists) {
    const Schema schema = configurationOf(sampleModules().modules).schema;
    InfobaseManager databases = manager(configurationOf(sampleModules().modules));
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    databases.setPassword(name_, "user", "секрет");
    auto server =
        std::make_unique<RunningServer>(manager(configurationOf(sampleModules().modules)));
    TestProxy proxy(server->port());
    using Lists = std::vector<std::string>;

    Desk desk(proxy.address(server->address()), name_, schema);
    const auto create = [&desk](const std::string& record,
                                const std::function<void(Record&)>& change) {
        const RecordKey key = desk.workspace.create(record);
        desk.workspace.edit(key, change);
        EXPECT_EQ(desk.save(key), 1);
        return key;
    };
    const RecordKey unit =
        create("sample_unit", [](Record& record) { record.set("title", text("шт")); });
    for (const char* title : {"Болт", "Гайка", "Шайба"}) {
        create("sample_product", [&](Record& record) {
            record.set("title", text(title));
            record.set("unit", Value(unit.id));
        });
    }
    const ListQuery products{.record = "sample_product", .fields = {"title", "unit"}, .limit = 2};
    const auto titles = [](const ListPage& page) {
        std::vector<Value> read;
        for (const ListRow& row : page.rows) {
            read.push_back(row.cells.at(0).value);
        }
        return read;
    };
    {
        SCOPED_TRACE("части, созданные последними - первыми");
        const ListPage first = desk.list(products);
        EXPECT_EQ(titles(first), (std::vector<Value>{text("Шайба"), text("Гайка")}));
        EXPECT_EQ(first.rows.at(0).version, 1);
        EXPECT_EQ(first.rows.at(0).cells.at(1).value, Value(unit.id));
        EXPECT_EQ(first.rows.at(0).cells.at(1).presentation, text("шт"));
        ASSERT_TRUE(first.next);

        ListQuery query = products;
        query.after = first.next;
        // Связь оборвалась до ответа: запрос повторяется сам.
        proxy.dropReplies();
        std::optional<ListPage> second;
        desk.workspace.list(query, [&second](Result<ListPage> page) { second = page.get(); });
        proxy.cut();
        EXPECT_TRUE(desk.waitUntil([&] { return second && desk.workspace.isOnline(); }));
        EXPECT_EQ(titles(second.value()), std::vector<Value>{text("Болт")});
        EXPECT_FALSE(second->next);
    }
    {
        SCOPED_TRACE("неверный запрос");
        ListQuery query = products;
        query.sort = {"unit", false};
        try {
            desk.list(query);
            ADD_FAILURE();
        } catch (const ServerError& error) {
            EXPECT_EQ(error.code(), ErrorCode::BadRequest);
        }
        query.record = "nothing";
        EXPECT_THROW(desk.list(query), ServerError);
        EXPECT_TRUE(desk.workspace.isOnline());
    }
    {
        SCOPED_TRACE("права");
        Desk user(server->address(), name_, schema, {}, "user");
        const ListPage hidden = user.list(products);
        EXPECT_TRUE(hidden.rows.empty());
        EXPECT_FALSE(hidden.next);
        user.openList("sample_product");

        const RecordKey role = create("platform_role", [](Record& record) {
            record.set("name", text("Кладовщик"));
            platform::kernel::Row& right = record.tablePart("rights").addRow();
            right.set("record", text("sample_product"));
            right.set("read", Value(true));
        });
        const RecordKey regular{"platform_user", platform::kernel::kRegularUserId};
        desk.open(regular);
        desk.workspace.edit(regular, [&role](Record& record) {
            record.tablePart("roles").addRow().set("role", Value(role.id));
        });
        desk.save(regular);
        const ListPage page = user.list(products);
        EXPECT_EQ(page.rows.size(), 2U);
        // Единицы измерения читать нельзя, но по ссылке видно, какая это единица (D-138).
        EXPECT_EQ(page.rows.at(0).cells.at(1).value, Value(unit.id));
        EXPECT_EQ(page.rows.at(0).cells.at(1).presentation, text("шт"));
    }
    {
        SCOPED_TRACE("открытые списки");
        auto second = std::make_unique<Desk>(server->address(), name_, schema);
        EXPECT_THROW(desk.workspace.openList("nothing"), platform::kernel::KernelError);
        EXPECT_THROW(desk.workspace.closeList("sample_unit"), WorkspaceError);
        desk.openList("sample_product");
        desk.openList("sample_unit");
        desk.openList("sample_product");
        EXPECT_TRUE(second->waitLists({"sample_product", "sample_unit"}));
        EXPECT_TRUE(second->waitUntil([&second] { return second->listsChanged >= 1; }));
        EXPECT_EQ(desk.listsChanged, 0);
        second->closeList("sample_product");
        EXPECT_TRUE(desk.waitLists({"sample_unit"}));
        EXPECT_EQ(second->workspace.lists(), Lists{"sample_unit"});
        second.reset();

        // Без связи: сервер узнаёт после подключения.
        const auto certificate = server->certificate();
        server.reset();
        EXPECT_TRUE(desk.waitUntil([&desk] { return !desk.workspace.isOnline(); }));
        desk.workspace.closeList("sample_unit");
        desk.workspace.openList("sample_note");
        const int restored = desk.restored;
        server = std::make_unique<RunningServer>(
            manager(configurationOf(sampleModules().modules)), OpenedInfobases{},
            platform::server::NetworkTimeouts{}, nullptr, certificate);
        proxy.connectTo(server->port());
        EXPECT_TRUE(desk.waitUntil([&] { return desk.restored > restored; }));
        const Desk third(server->address(), name_, schema);
        EXPECT_EQ(third.workspace.lists(), Lists{"sample_note"});
        EXPECT_EQ(third.listsChanged, 0);
    }
}

// Сквозной сценарий этапа 4: записи открыты из списка, связь рвётся во время сохранения, а другой
// клиент тем временем меняет ту же и соседнюю запись. Что стало с пакетом, известно, перечитано
// только изменившееся.
TEST_F(InfobaseTest, LostCommitMeetsForeignChanges) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    const RunningServer server(manager(schema));
    TestProxy proxy(server.port());
    constexpr std::size_t kLargeTitle = 100'000;

    Desk author(server.address(), name_, schema);
    for (const std::string& title :
         {std::string("Болт"), std::string("Гайка"), std::string(kLargeTitle, 'a')}) {
        const RecordKey key = author.workspace.create("trade_product");
        author.set(key, "title", text(title));
        ASSERT_EQ(author.save(key), 1);
    }

    Desk desk(proxy.address(server.address()), name_, schema);
    const auto received = [&desk] { return desk.workspace.traffic().received; };
    std::uint64_t before = received();
    const ListPage page =
        desk.list({.record = "trade_product", .fields = {"title"}, .sort = {"created_at", false}});
    ASSERT_EQ(page.rows.size(), 3U);
    // Длинный текст пришёл в список только началом.
    EXPECT_LT(received() - before, kLargeTitle / 10);
    std::vector<RecordKey> keys;
    for (const ListRow& row : page.rows) {
        keys.push_back({"trade_product", row.id});
        desk.open(keys.back());
    }
    const RecordKey& bolt = keys[0];
    const RecordKey& nut = keys[1];
    const auto stored = [&](const std::string& column) {
        return query(name_, "SELECT " + column + " FROM trade_product WHERE id = '" +
                                bolt.id.toString() + "'");
    };
    using Changed = std::vector<std::pair<RecordKey, RecordUpdate>>;
    const Changed both = {{bolt, RecordUpdate::Refreshed}, {nut, RecordUpdate::Refreshed}};
    {
        SCOPED_TRACE("пакет дошёл, ответ - нет");
        desk.set(bolt, "price", price(1));
        proxy.dropReplies();
        std::int64_t version = 0;
        desk.workspace.save(bolt, [&version](Result<SavedRecord> saved) {
            EXPECT_NO_THROW(version = saved.get().version);
        });
        const auto deadline = std::chrono::steady_clock::now() + 30s;
        while (stored("version") != "2" && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
        }
        author.open(bolt);
        author.set(bolt, "title", text("Болт М8"));
        EXPECT_EQ(author.save(bolt), 3);
        author.set(nut, "title", text("Гайка М8"));
        EXPECT_EQ(author.save(nut), 2);

        before = received();
        proxy.cut();
        EXPECT_TRUE(desk.waitUntil([&desk] { return desk.restored == 1; }));
        // Своё сохранение не выглядит чужим, а чужие поверх него видны.
        EXPECT_EQ(version, 2);
        std::sort(desk.updates.begin(), desk.updates.end());
        Changed expected = both;
        std::sort(expected.begin(), expected.end());
        EXPECT_EQ(desk.updates, expected);
        EXPECT_EQ(desk.workspace.record(bolt).version(), 3);
        EXPECT_EQ(desk.workspace.record(bolt).get("title"), text("Болт М8"));
        EXPECT_EQ(desk.workspace.record(bolt).get("price"), price(1));
        EXPECT_EQ(desk.workspace.record(nut).get("title"), text("Гайка М8"));
        EXPECT_LT(received() - before, kLargeTitle / 5);
    }
    {
        SCOPED_TRACE("пакет не дошёл");
        desk.set(bolt, "price", price(2));
        proxy.dropRequests();
        bool conflicted = false;
        desk.workspace.save(bolt, [&conflicted](Result<SavedRecord> saved) {
            EXPECT_THROW(saved.get(), CommitConflict);
            conflicted = true;
        });
        author.set(bolt, "title", text("Болт М10"));
        EXPECT_EQ(author.save(bolt), 4);

        before = received();
        proxy.cut();
        EXPECT_TRUE(desk.waitUntil([&desk] { return desk.restored == 2; }));
        EXPECT_TRUE(conflicted);
        EXPECT_TRUE(desk.workspace.isOutdated(bolt));
        desk.resolve(bolt, ConflictAction::Carry);
        EXPECT_EQ(desk.save(bolt), 5);
        EXPECT_EQ(stored("title"), "Болт М10");
        EXPECT_EQ(stored("price"), "2.00");
        EXPECT_LT(received() - before, kLargeTitle / 5);
    }
}

// Проверка модуля работает в клиенте и на сервере, а обработчики - только на сервере (D-119).
TEST_F(InfobaseTest, ModuleChecksAndCompletesRecords) {
    const Schema schema = configurationOf(sampleModules().modules).schema;
    InfobaseManager databases = manager(configurationOf(sampleModules().modules));
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    auto server = std::make_unique<RunningServer>(manager(configurationOf(sampleModules().modules)),
                                                  databases.openAll(1));
    Desk desk(server->address(), name_, schema);
    const RecordKey note = desk.workspace.create("sample_note");
    {
        SCOPED_TRACE("обработчик дополнил запись");
        desk.set(note, "title", text("Болт  "));
        EXPECT_EQ(desk.save(note), 1);
        EXPECT_EQ(desk.workspace.record(note).get("title"), text("Болт"));
        EXPECT_FALSE(desk.workspace.isModified(note));
    }
    {
        SCOPED_TRACE("ошибка в обработчике");
        desk.set(note, "title", text("сбой"));
        try {
            desk.save(note);
            ADD_FAILURE() << "ошибка обработчика не замечена";
        } catch (const ServerError& error) {
            EXPECT_EQ(error.code(), ErrorCode::Internal);
            EXPECT_NE(std::string(error.what()).find("sample"), std::string::npos) << error.what();
        }
        EXPECT_NE(server->log().find("обработчик sample сломался"), std::string::npos)
            << server->log();
        EXPECT_EQ(query(name_, "SELECT title FROM sample_note"), "Болт");
        desk.set(note, "title", text("Гайка "));
        EXPECT_EQ(desk.save(note), 2);
        EXPECT_EQ(desk.workspace.record(note).get("title"), text("Гайка"));
    }
    {
        SCOPED_TRACE("проверка на сервере и повтор пакета");
        ServerConnection connection(server->address());
        connection.openInfobase(name_, sameSchema(schema));
        connection.login("admin", "секрет");
        Record other = Record::create(schema.get("sample_note"));
        other.set("title", text("плохое название"));
        EXPECT_THROW(connection.commit({Uuid::generateV7(), {other.collectChanges()}}),
                     CommitInvalid);
        other.set("title", text("Винт "));
        const Commit commit{Uuid::generateV7(), {other.collectChanges()}};
        connection.commit(commit);
        const std::vector<SavedRecord> repeated = connection.commit(commit);
        ASSERT_TRUE(repeated.at(0).snapshot);
        EXPECT_EQ(
            Record::fromSnapshot(schema.get("sample_note"), *repeated[0].snapshot).get("title"),
            text("Винт"));
    }
    {
        SCOPED_TRACE("клиент находит ошибку сам, даже без связи");
        desk.set(note, "title", text("плохое название"));
        server.reset();
        ASSERT_TRUE(desk.waitUntil([&] { return !desk.workspace.isOnline(); }));
        EXPECT_THROW(desk.save(note), CommitInvalid);
        desk.set(note, "title", text("Шайба"));
        EXPECT_THROW(desk.save(note), WorkspaceError);
    }
}
