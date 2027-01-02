#include "NetworkServer.hpp"

#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "SameSchema.hpp"
#include "TestCertificate.hpp"
#include "TestDelivery.hpp"
#include "TestProxy.hpp"
#include <platform/client/ServerConnection.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/PlatformRole.hpp>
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
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using platform::client::CommitConflict;
using platform::client::CommitInvalid;
using platform::client::ConnectionError;
using platform::client::DeliveryFile;
using platform::client::ServerConnection;
using platform::client::ServerError;
using platform::client::ServerInfo;
using platform::client::User;
using platform::client::test::sameSchema;
using platform::client::test::TestCertificate;
using platform::kernel::Commit;
using platform::kernel::FieldType;
using platform::kernel::kAdministratorUserId;
using platform::kernel::kInfobaseAdministratorRoleId;
using platform::kernel::kRegularUserId;
using platform::kernel::PlatformRole;
using platform::kernel::PlatformUser;
using platform::kernel::Record;
using platform::kernel::Row;
using platform::kernel::Schema;
using platform::kernel::Uuid;
using platform::kernel::Value;
using platform::protocol::CatalogRecord;
using platform::protocol::ChangedRecord;
using platform::protocol::ErrorCode;
using platform::protocol::FetchItem;
using platform::protocol::FetchResult;
using platform::protocol::FetchStatus;
using platform::protocol::History;
using platform::protocol::HistoryValue;
using platform::protocol::RecordRef;
using platform::protocol::SavedRecord;
using platform::server::Configuration;
using platform::server::DataLossPolicy;
using platform::server::Delivery;
using platform::server::InfobaseManager;
using platform::server::InfobaseRegistry;
using platform::server::InfobaseState;
using platform::server::NetworkTimeouts;
using platform::server::OpenedInfobases;
using platform::server::test::InfobaseTest;
using platform::server::test::RunningServer;
using platform::server::test::SameModules;
using platform::server::test::TestDelivery;
using platform::server::test::TestProxy;
using platform::storage::DatabaseEngine;
using platform::storage::DatabaseServer;

namespace {

namespace asio = boost::asio;

ErrorCode refusal(const std::function<void()>& call) {
    try {
        call();
    } catch (const ServerError& error) {
        return error.code();
    }
    return ErrorCode::Unspecified;
}

} // namespace

// Закрытая база открывается без перезапуска сервера, когда администратор её обновил (D-072).
TEST_F(InfobaseTest, ClientChoosesInfobase) {
    manager(firstVersion()).create(name_);
    const Schema next = productSchema({{"title", FieldType::text()},
                                       {"price", FieldType::decimal(15, 2)},
                                       {"note", FieldType::text()}});
    OpenedInfobases opened = manager(next).openAll(1);
    ASSERT_TRUE(opened.infobases.empty());
    const RunningServer server(manager(next), std::move(opened));

    ServerConnection connection(server.address());
    EXPECT_EQ(connection.serverInfo().platformVersion, platform::kernel::version());
    // После отказа сервера можно попробовать ещё раз на том же соединении.
    EXPECT_EQ(refusal([&] { connection.openInfobase("no_such_base", sameSchema(next)); }),
              ErrorCode::InfobaseNotFound);
    EXPECT_EQ(refusal([&] { connection.openInfobase(name_, sameSchema(next)); }),
              ErrorCode::InfobaseNotUpdated);

    ASSERT_EQ(manager(next).update(name_, DataLossPolicy::Ask).state, InfobaseState::Ready);
    EXPECT_NO_THROW(connection.openInfobase(name_, sameSchema(next)));
    EXPECT_NO_THROW(connection.ping());
    EXPECT_EQ(refusal([&] { connection.openInfobase(name_, sameSchema(next)); }),
              ErrorCode::BadRequest);
    // Теперь базу держит сервер.
    EXPECT_EQ(manager(next).update(name_, DataLossPolicy::Ask).state, InfobaseState::Busy);

    // Описание Record у клиента другое: он не работает, сколько бы модулей ни совпало (D-064).
    ServerConnection second(server.address());
    EXPECT_EQ(refusal([&] { second.openInfobase(name_, sameSchema(firstVersion())); }),
              ErrorCode::SchemaMismatch);
}

// Клиента скачивают до входа, и это может занять больше времени, чем дано на вход (D-121). Клиент
// не из поставки сервера к базе не подключится (D-139).
TEST_F(InfobaseTest, ClientDownloadsDelivery) {
    const std::string program(600'000, 'x');
    const TestDelivery folder(program);
    const RunningServer server(manager(firstVersion()), {}, {500ms}, nullptr,
                               std::make_shared<TestCertificate>(),
                               std::make_shared<const Delivery>(folder.read()));

    ServerConnection connection(server.address());
    const ServerInfo info = connection.serverInfo();
    EXPECT_EQ(info.clientVersion, folder.read().find("linux-x86_64")->version);
    ASSERT_EQ(info.files.size(), 4U);
    const DeliveryFile& file = info.files[0];
    EXPECT_EQ(file.path, "bin/platform_client");
    std::string downloaded;
    while (downloaded.size() < file.size) {
        const std::string part = connection.readFilePart(file, downloaded.size());
        ASSERT_FALSE(part.empty());
        downloaded += part;
        std::this_thread::sleep_for(300ms);
    }
    EXPECT_EQ(downloaded, program + " linux-x86_64");
    EXPECT_EQ(connection.readFilePart(file, file.size), "");

    DeliveryFile unknown = file;
    unknown.sha256[0] = static_cast<char>(unknown.sha256[0] + 1);
    EXPECT_EQ(refusal([&] { connection.readFilePart(unknown, 0); }), ErrorCode::BadRequest);
    std::filesystem::remove(folder.path("clients/linux-x86_64/bin/platform_client"));
    EXPECT_EQ(refusal([&] { connection.readFilePart(file, 0); }), ErrorCode::Internal);
    EXPECT_EQ(refusal([&] { connection.openInfobase(name_, sameSchema(firstVersion())); }),
              ErrorCode::VersionMismatch);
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
    connection.openInfobase(name_, sameSchema(firstVersion()));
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
    // Ключ черновиков от входа к входу один, у каждого пользователя свой (D-092).
    databases.setPassword(name_, "user", "пароль");
    ServerConnection again(server.address());
    again.openInfobase(name_, sameSchema(firstVersion()));
    EXPECT_EQ(again.login("admin", "секрет").draftKey, user.draftKey);
    ServerConnection other(server.address());
    other.openInfobase(name_, sameSchema(firstVersion()));
    EXPECT_NE(other.login("user", "пароль").draftKey, user.draftKey);
    EXPECT_NO_THROW(connection.ping());
}

TEST_F(InfobaseTest, ClientFetches) {
    InfobaseManager databases = manager(firstVersion());
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    NetworkTimeouts timeouts;
    timeouts.reply = 200ms;
    auto server =
        std::make_unique<RunningServer>(manager(firstVersion()), databases.openAll(1), timeouts);

    ServerConnection connection(server->address());
    connection.openInfobase(name_, sameSchema(firstVersion()));
    const FetchItem admin{std::string(PlatformUser::kRecordName), kAdministratorUserId};
    EXPECT_EQ(refusal([&] { connection.fetch({admin}); }), ErrorCode::BadRequest);
    EXPECT_EQ(refusal([&] { connection.list({.record = admin.record}); }), ErrorCode::BadRequest);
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

    // Клиент завис посреди большого ответа: остановка сервера ждёт его недолго.
    addBolt(name_);
    execute(name_, "UPDATE trade_product SET title = repeat('a', 10000000)");
    TestProxy proxy(server->port());
    ServerConnection hung(proxy.address(server->address()));
    hung.openInfobase(name_, sameSchema(firstVersion()));
    hung.login("admin", "секрет");
    proxy.holdReplies();
    auto answer = std::async(std::launch::async, [&hung] {
        return hung.fetch(
            {{"trade_product", Uuid::parse("00000000-0000-7000-8000-000000000001").value()}});
    });
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (!proxy.isReplyHeld() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(10ms);
    }
    EXPECT_TRUE(proxy.isReplyHeld());
    server.reset();
    // Сервер ушёл сам, а не потому, что у клиента кончился срок ожидания.
    EXPECT_EQ(answer.wait_for(0s), std::future_status::timeout);
    proxy.cut();
    EXPECT_THROW(answer.get(), ConnectionError);
}

TEST_F(InfobaseTest, ClientCommits) {
    const Schema schema = productSchema(
        {{"title", FieldType::text(), true}, {"owner", FieldType::reference("platform_user")}});
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    OpenedInfobases opened = databases.openAll(1);
    const RunningServer server(manager(schema), std::move(opened));
    const auto newProduct = [&schema](const std::string& title) {
        Record product = Record::create(schema.get("trade_product"));
        product.set("title", title);
        return product;
    };

    ServerConnection connection(server.address());
    connection.openInfobase(name_, sameSchema(schema));
    Record product = newProduct("Болт");
    const Commit create{Uuid::generateV7(), {product.collectChanges()}};
    EXPECT_EQ(refusal([&] { connection.commit(create); }), ErrorCode::BadRequest);
    connection.login("admin", "секрет");

    const std::vector<SavedRecord> created = connection.commit(create);
    ASSERT_EQ(created.size(), 1U);
    ASSERT_TRUE(created[0].stamp);
    EXPECT_EQ(created[0].version, 1);
    EXPECT_EQ(created[0].stamp->user, kAdministratorUserId);
    // Повтор после обрыва: прежний ответ, запись второй раз не создаётся.
    const std::vector<SavedRecord> repeated = connection.commit(create);
    ASSERT_EQ(repeated.size(), 1U);
    ASSERT_TRUE(repeated[0].stamp);
    EXPECT_EQ(repeated[0].stamp->time, created[0].stamp->time);
    product.acceptChanges(*created[0].stamp);

    Record stale = product;
    product.set("title", std::string("Гайка"));
    const Commit update{Uuid::generateV7(), {product.collectChanges()}};
    EXPECT_EQ(connection.commit(update).at(0).version, 2);
    EXPECT_EQ(connection.commit(update).at(0).version, 2);
    const std::vector<FetchResult> fetched = connection.fetch({{"trade_product", product.id()}});
    ASSERT_EQ(fetched.at(0).status, FetchStatus::Changed);
    EXPECT_EQ(fetched[0].snapshot->version, 2);

    stale.set("title", std::string("Шайба"));
    try {
        connection.commit({Uuid::generateV7(), {stale.collectChanges()}});
        ADD_FAILURE() << "конфликта нет";
    } catch (const CommitConflict& conflict) {
        EXPECT_EQ(conflict.id(), product.id());
        EXPECT_EQ(conflict.expected(), 1);
        EXPECT_EQ(conflict.actual(), 2);
    }

    const Record untitled = Record::create(schema.get("trade_product"));
    try {
        connection.commit({Uuid::generateV7(), {untitled.collectChanges()}});
        ADD_FAILURE() << "проверка не сработала";
    } catch (const CommitInvalid& invalid) {
        EXPECT_EQ(invalid.id(), untitled.id());
        ASSERT_EQ(invalid.errors().size(), 1U);
        EXPECT_EQ(invalid.errors()[0].path, "title");
    }

    // Владелец - пользователь, которого нет.
    Record orphan = newProduct("Винт");
    orphan.set("owner", Uuid::generateV7());
    EXPECT_EQ(refusal([&] { connection.commit({Uuid::generateV7(), {orphan.collectChanges()}}); }),
              ErrorCode::MissingReference);
    EXPECT_NO_THROW(connection.ping());
}

// Права - объединение прав ролей пользователя, роли выдают обычным Commit (D-066, D-080).
// Уведомления приходят только тем, кто вправе читать запись, и по правам на сейчас (D-085).
TEST_F(InfobaseTest, ClientRespectsRights) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    databases.setPassword(name_, "user", "пароль");
    OpenedInfobases opened = databases.openAll(1);
    const RunningServer server(manager(schema), std::move(opened));
    const auto connect = [&](const std::string& login, const std::string& password) {
        auto connection = std::make_unique<ServerConnection>(server.address());
        connection->openInfobase(name_, sameSchema(schema));
        connection->login(login, password);
        return connection;
    };
    const auto admin = connect("admin", "секрет");
    const auto user = connect("user", "пароль");
    EXPECT_TRUE(admin->fetchCatalog().all);
    EXPECT_FALSE(user->fetchCatalog().all);
    EXPECT_TRUE(user->fetchCatalog().records.empty());
    user->subscribe({"trade_product"});
    const auto save = [](ServerConnection& connection, Record& record) {
        const std::vector<SavedRecord> saved =
            connection.commit({Uuid::generateV7(), {record.collectChanges()}});
        record.acceptChanges(saved.at(0).stamp.value());
        return record.version();
    };
    const auto commitRefusal = [](ServerConnection& connection, const Record& record) {
        return refusal([&] { connection.commit({Uuid::generateV7(), {record.collectChanges()}}); });
    };
    const auto load = [&schema](ServerConnection& connection, std::string_view record,
                                const Uuid& id) {
        const std::vector<FetchResult> fetched = connection.fetch({{std::string(record), id}});
        return Record::fromSnapshot(schema.get(record), fetched.at(0).snapshot.value());
    };

    Record product = Record::create(schema.get("trade_product"));
    product.set("title", std::string("Болт"));
    save(*admin, product);
    EXPECT_TRUE(user->waitForChanges(200ms).empty());
    const FetchItem item{"trade_product", product.id()};
    // Без ролей запись не отличить от той, которой нет.
    EXPECT_EQ(user->fetch({item}).at(0).status, FetchStatus::Missing);
    EXPECT_TRUE(user->fetchHistory({"trade_product", product.id()}).items.empty());
    EXPECT_FALSE(user->fetchVersion("trade_product", product.id(), 1).has_value());
    product.set("title", std::string("Гайка"));
    EXPECT_EQ(commitRefusal(*user, product), ErrorCode::AccessDenied);

    Record role = Record::create(schema.get(PlatformRole::kRecordName));
    role.set(PlatformRole::kName, std::string("Кладовщик"));
    Row& products = role.tablePart(PlatformRole::kRights).addRow();
    const Uuid productRights = products.id();
    products.set(PlatformRole::kRecord, std::string("trade_product"));
    products.set(PlatformRole::kRead, true);
    save(*admin, role);
    Record regular = load(*admin, PlatformUser::kRecordName, kRegularUserId);
    Row& grant = regular.tablePart(PlatformUser::kRoles).addRow();
    const Uuid grantedRole = grant.id();
    grant.set(PlatformUser::kRole, role.id());
    save(*admin, regular);

    // Только чтение. Каталог показывает право сразу (D-133).
    EXPECT_EQ(user->fetchCatalog().records, std::vector<CatalogRecord>{{"trade_product"}});
    EXPECT_EQ(user->fetch({item}).at(0).status, FetchStatus::Changed);
    EXPECT_EQ(commitRefusal(*user, product), ErrorCode::AccessDenied);
    Record heardProduct = Record::create(schema.get("trade_product"));
    heardProduct.set("title", std::string("Шайба"));
    save(*admin, heardProduct);
    const std::vector<ChangedRecord> heard = user->waitForChanges(10s);
    ASSERT_EQ(heard.size(), 1U);
    EXPECT_EQ(heard[0].id, heardProduct.id());
    EXPECT_EQ(heard[0].version, 1);

    // Представление видно и без права читать запись (D-138).
    const std::vector<RecordRef> roleRefs{
        {std::string(PlatformRole::kRecordName), Uuid::generateV7()},
        {std::string(PlatformRole::kRecordName), role.id()}};
    const std::vector<Value> roleNames{Value{}, std::string("Кладовщик")};
    EXPECT_EQ(user->fetchPresentations(roleRefs), roleNames);
    EXPECT_EQ(user->fetch({{roleRefs[1].record, role.id()}}).at(0).status, FetchStatus::Missing);

    // Изменение товаров, а роли - только у администратора, даже с правом в роли.
    role.tablePart(PlatformRole::kRights).findRow(productRights)->set(PlatformRole::kChange, true);
    Row& roles = role.tablePart(PlatformRole::kRights).addRow();
    roles.set(PlatformRole::kRecord, std::string(PlatformRole::kRecordName));
    roles.set(PlatformRole::kRead, true);
    roles.set(PlatformRole::kChange, true);
    save(*admin, role);
    // Что клиент узнаёт о правах на товары (D-146).
    const auto rightsOfProducts = [&user] {
        for (const CatalogRecord& known : user->fetchCatalog().records) {
            if (known.record == "trade_product") {
                return known;
            }
        }
        return CatalogRecord{};
    };
    EXPECT_EQ(rightsOfProducts(), (CatalogRecord{"trade_product", true, false}));
    // Роли и с правом в роли меняет только администратор.
    for (const CatalogRecord& known : user->fetchCatalog().records) {
        if (known.record == PlatformRole::kRecordName) {
            EXPECT_FALSE(known.change);
        }
    }
    EXPECT_EQ(save(*user, product), 2);
    // История частями, с именами авторов: читать пользователей для этого не нужно (D-138).
    const History latest = user->fetchHistory({"trade_product", product.id(), 0, 1});
    ASSERT_EQ(latest.items.size(), 1U);
    EXPECT_TRUE(latest.more);
    EXPECT_EQ(latest.items[0].version, 2);
    EXPECT_EQ(latest.items[0].values,
              (std::vector<HistoryValue>{{"", std::nullopt, "title", "Болт", "Гайка"}}));
    const History created = user->fetchHistory({"trade_product", product.id(), 2});
    ASSERT_EQ(created.items.size(), 1U);
    EXPECT_FALSE(created.more);
    EXPECT_EQ(created.items[0].userName, "Администратор");
    const auto oldVersion = user->fetchVersion("trade_product", product.id(), 1);
    ASSERT_TRUE(oldVersion.has_value());
    EXPECT_EQ(Record::fromSnapshot(schema.get("trade_product"), *oldVersion).get("title"),
              Value(std::string("Болт")));
    EXPECT_FALSE(user->fetchVersion("trade_product", product.id(), 3).has_value());
    EXPECT_EQ(refusal([&] { user->fetchHistory({"trade_product", product.id(), 0, 101}); }),
              ErrorCode::BadRequest);
    product.setDeleted(true);
    EXPECT_EQ(commitRefusal(*user, product), ErrorCode::AccessDenied);
    role.set(PlatformRole::kName, std::string("Главный кладовщик"));
    EXPECT_EQ(commitRefusal(*user, role), ErrorCode::AccessDenied);
    Row& marking = *role.tablePart(PlatformRole::kRights).findRow(productRights);
    marking.set(PlatformRole::kChange, false);
    marking.set(PlatformRole::kMarkDeleted, true);
    save(*admin, role);
    EXPECT_EQ(rightsOfProducts(), (CatalogRecord{"trade_product", false, true}));

    // Встроенный администратор не теряет доступ.
    const auto invalidPath = [](ServerConnection& connection, const Record& record) {
        try {
            connection.commit({Uuid::generateV7(), {record.collectChanges()}});
        } catch (const CommitInvalid& invalid) {
            return invalid.errors().at(0).path;
        }
        return std::string();
    };
    Record self = load(*admin, PlatformUser::kRecordName, kAdministratorUserId);
    const Uuid granted = self.tablePart(PlatformUser::kRoles).rows().at(0).id();
    self.tablePart(PlatformUser::kRoles).removeRow(granted);
    EXPECT_EQ(invalidPath(*admin, self), PlatformUser::kRoles);
    Record administrators = load(*admin, PlatformRole::kRecordName, kInfobaseAdministratorRoleId);
    administrators.setDeleted(true);
    EXPECT_EQ(invalidPath(*admin, administrators), "deleted");
    // И другие правила пользователей: встроенных не удалить, логин у каждого свой.
    Record builtin = regular;
    builtin.setDeleted(true);
    EXPECT_EQ(invalidPath(*admin, builtin), "deleted");
    Record another = Record::create(schema.get(PlatformUser::kRecordName));
    another.set(PlatformUser::kName, std::string("Иванов"));
    another.set(PlatformUser::kLogin, std::string("ADMIN"));
    EXPECT_EQ(invalidPath(*admin, another), PlatformUser::kLogin.name);
    another.set(PlatformUser::kLogin, std::string("ivanov"));
    save(*admin, another);

    // Роль забрали - уведомлений больше нет.
    regular.tablePart(PlatformUser::kRoles).removeRow(grantedRole);
    save(*admin, regular);
    heardProduct.set("title", std::string("Винт"));
    save(*admin, heardProduct);
    EXPECT_TRUE(user->waitForChanges(200ms).empty());
}

// Об изменении узнают другие подписанные соединения, а не автор (D-085).
TEST_F(InfobaseTest, ClientsHearAboutChanges) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    OpenedInfobases opened = databases.openAll(1);
    const RunningServer server(manager(schema), std::move(opened));

    ServerConnection author(server.address());
    ServerConnection listener(server.address());
    for (ServerConnection* connection : {&author, &listener}) {
        connection->openInfobase(name_, sameSchema(schema));
        EXPECT_EQ(refusal([&] { connection->subscribe({"trade_product"}); }),
                  ErrorCode::BadRequest);
        connection->login("admin", "секрет");
        connection->subscribe({"trade_product"});
    }
    // Отказ не меняет набор подписок.
    EXPECT_EQ(refusal([&] { listener.subscribe({"nothing"}); }), ErrorCode::BadRequest);

    Record product = Record::create(schema.get("trade_product"));
    product.set("title", std::string("Болт"));
    const auto save = [&author, &product] {
        const std::vector<SavedRecord> saved =
            author.commit({Uuid::generateV7(), {product.collectChanges()}});
        if (saved.at(0).stamp) {
            product.acceptChanges(*saved.at(0).stamp);
        }
        return saved.at(0).stamp.has_value();
    };

    ASSERT_TRUE(save());
    const std::vector<ChangedRecord> heard = listener.waitForChanges(10s);
    ASSERT_EQ(heard.size(), 1U);
    EXPECT_EQ(heard[0].record, "trade_product");
    EXPECT_EQ(heard[0].id, product.id());
    EXPECT_EQ(heard[0].version, 1);
    EXPECT_TRUE(author.waitForChanges(200ms).empty());
    // Пустое ожидание соединение не портит.
    const FetchItem item{"trade_product", product.id()};
    EXPECT_EQ(author.fetch({item}).at(0).status, FetchStatus::Changed);

    EXPECT_FALSE(save());
    EXPECT_TRUE(listener.waitForChanges(200ms).empty());

    listener.subscribe({});
    product.set("title", std::string("Гайка"));
    ASSERT_TRUE(save());
    EXPECT_TRUE(listener.waitForChanges(200ms).empty());
    EXPECT_NO_THROW(listener.ping());
}

// У каждой базы свои рабочие потоки: запросы, которые ждут одну, не задерживают другую (D-083).
TEST_F(InfobaseTest, SlowInfobaseDoesNotStopOthers) {
    const Schema schema = firstVersion();
    const std::string other = name_ + "_b";
    InfobaseManager databases = manager(schema);
    for (const std::string& infobase : {name_, other}) {
        databases.create(infobase);
        databases.setPassword(infobase, "admin", "секрет");
    }
    OpenedInfobases opened = databases.openAll(1);
    ASSERT_EQ(opened.infobases.size(), 2U);
    const RunningServer running(manager(schema), std::move(opened));
    const auto connect = [&](const std::string& infobase) {
        auto connection = std::make_unique<ServerConnection>(running.address());
        connection->openInfobase(infobase, sameSchema(schema));
        connection->login("admin", "секрет");
        return connection;
    };
    // Больше, чем было общих потоков до D-083.
    std::vector<std::unique_ptr<ServerConnection>> slow;
    for (int i = 0; i < 5; ++i) {
        slow.push_back(connect(name_));
    }
    const auto quick = connect(other);
    const FetchItem product{"trade_product", Uuid::generateV7()};

    std::vector<std::future<std::vector<FetchResult>>> waiting;
    // Объявлены после waiting: при неудаче блокировка снимается раньше, чем ждут ответов.
    const auto blocker = server()->connect("infobase_" + name_);
    auto lock = blocker->begin();
    lock->execute("LOCK TABLE trade_product IN ACCESS EXCLUSIVE MODE");
    for (const auto& connection : slow) {
        waiting.push_back(std::async(std::launch::async, [&product, client = connection.get()] {
            return client->fetch({product});
        }));
    }
    const auto lockWaiters = [this] {
        return query(name_, "SELECT count(*) FROM pg_stat_activity "
                            "WHERE datname = current_database() AND wait_event_type = 'Lock'");
    };
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (lockWaiters() == "0" && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(10ms);
    }
    ASSERT_NE(lockWaiters(), "0");
    // Остальным запросам нужно время дойти до сервера и встать в очередь.
    std::this_thread::sleep_for(500ms);

    EXPECT_EQ(quick->fetch({product}).at(0).status, FetchStatus::Missing);
    for (const auto& answer : waiting) {
        EXPECT_EQ(answer.wait_for(0ms), std::future_status::timeout);
    }
    lock.reset();
    for (auto& answer : waiting) {
        EXPECT_EQ(answer.get().at(0).status, FetchStatus::Missing);
    }
}

// Базы открыты, только пока список баз у этого сервера (D-082).
TEST_F(InfobaseTest, LostListClosesInfobases) {
    InfobaseManager databases = manager(firstVersion());
    databases.create(name_);
    OpenedInfobases opened = databases.openAll(1);
    ASSERT_EQ(opened.infobases.size(), 1U);
    auto serverLock = databases.lockServer();
    ASSERT_TRUE(serverLock != nullptr);
    std::vector<std::string> log;
    InfobaseRegistry registry(databases, 1, std::move(opened.infobases), std::move(serverLock),
                              [&log](const std::string& text) { log.push_back(text); });
    registry.checkConnections();
    EXPECT_EQ(registry.open(name_).refusal, InfobaseRegistry::Refusal::None);

    // Связь оборвалась, и список взял другой сервер.
    server()->connect(catalog_)->begin()->query(
        "SELECT pg_terminate_backend(pid, 10000) FROM pg_stat_activity "
        "WHERE datname = current_database() AND pid <> pg_backend_pid()");
    auto other = manager(firstVersion()).lockServer();
    ASSERT_TRUE(other != nullptr);
    registry.checkConnections();
    registry.checkConnections();
    EXPECT_EQ(registry.open(name_).refusal, InfobaseRegistry::Refusal::Unavailable);

    other.reset();
    registry.checkConnections();
    EXPECT_EQ(registry.open(name_).refusal, InfobaseRegistry::Refusal::None);
    EXPECT_EQ(log, (std::vector<std::string>{
                       "Список информационных баз занял другой сервер, базы закрыты",
                       name_ + ": открыта"}));
}

// После перезапуска PostgreSQL сервер восстанавливается сам (D-082).
TEST_F(InfobaseTest, ServerSurvivesLostConnections) {
    const Schema schema = firstVersion();
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    addBolt(name_);
    OpenedInfobases opened = databases.openAll(1);
    ASSERT_EQ(opened.infobases.size(), 1U);
    auto serverLock = manager(schema).lockServer();
    ASSERT_TRUE(serverLock != nullptr);
    const RunningServer running(manager(schema), std::move(opened), {}, std::move(serverLock));
    const FetchItem bolt{"trade_product",
                         Uuid::parse("00000000-0000-7000-8000-000000000001").value()};

    ServerConnection client(running.address());
    client.openInfobase(name_, sameSchema(schema));
    client.login("admin", "секрет");
    EXPECT_EQ(client.fetch({bolt}).at(0).status, FetchStatus::Changed);

    {
        SCOPED_TRACE("оборвалось только подключение, на котором сохраняется пакет");
        Record product = Record::fromSnapshot(schema.get("trade_product"),
                                              client.fetch({bolt}).at(0).snapshot.value());
        product.set("title", std::string("Гайка"));
        std::future<std::vector<SavedRecord>> saving;
        // Объявлены после saving: при неудаче блокировка снимается раньше, чем ждут ответа.
        const auto blocker = server()->connect("infobase_" + name_);
        auto lock = blocker->begin();
        lock->execute("LOCK TABLE trade_product IN ACCESS EXCLUSIVE MODE");
        saving = std::async(std::launch::async, [&client, &product] {
            return client.commit({Uuid::generateV7(), {product.collectChanges()}});
        });
        const auto terminated = [this] {
            return query(name_, "SELECT count(pg_terminate_backend(pid, 10000)) FROM "
                                "pg_stat_activity WHERE datname = current_database() AND "
                                "wait_event_type = 'Lock'") != "0";
        };
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        bool done = terminated();
        while (!done && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
            done = terminated();
        }
        EXPECT_TRUE(done);
        lock.reset();
        EXPECT_EQ(saving.get().at(0).version, 2);
    }

    // Обрывает и блокировку таблиц, и подключения пула, как перезапуск PostgreSQL. Ждёт, пока они
    // закроются.
    EXPECT_NE(query(name_, "SELECT count(pg_terminate_backend(pid, 10000)) FROM pg_stat_activity "
                           "WHERE datname = current_database() AND usename = current_user "
                           "AND pid <> pg_backend_pid()"),
              "0");
    EXPECT_EQ(refusal([&] { client.fetch({bolt}); }), ErrorCode::InfobaseUnavailable);
    EXPECT_THROW(client.ping(), ConnectionError);

    ServerConnection again(running.address());
    again.openInfobase(name_, sameSchema(schema));
    again.login("admin", "секрет");
    EXPECT_EQ(again.fetch({bolt}).at(0).status, FetchStatus::Changed);
    // Блокировка таблиц снова у сервера.
    EXPECT_EQ(manager(schema).update(name_, DataLossPolicy::Ask).state, InfobaseState::Busy);
}

TEST(NetworkServer, ClosesWrongConnections) {
    const auto manager = [] {
        return InfobaseManager(
            DatabaseServer::create(DatabaseEngine::PostgreSql, "host=/nonexistent"),
            std::make_unique<SameModules>(
                Configuration{platform::kernel::SchemaBuilder().build(), {}}));
    };
    // Клиент не доверяет чужому сертификату.
    const RunningServer server(manager());
    const TestCertificate stranger;
    EXPECT_THROW(ServerConnection({"127.0.0.1", server.port(), stranger.certificateFile()}),
                 ConnectionError);
    // Текст ошибки СУБД клиенту не уходит.
    ServerConnection connection(server.address());
    EXPECT_EQ(refusal([&] {
                  connection.openInfobase("demo",
                                          sameSchema(platform::kernel::SchemaBuilder().build()));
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
