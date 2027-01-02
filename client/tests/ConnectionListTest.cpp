#include "StubServer.hpp"
#include "TestFolder.hpp"
#include <platform/client/ConnectionList.hpp>
#include <platform/client/ServerConnection.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

using platform::client::ConnectionList;
using platform::client::SavedConnection;
using platform::client::ServerConnection;
using platform::client::test::StubReply;
using platform::client::test::StubServer;
using platform::client::test::TestFolder;

namespace {

namespace fs = std::filesystem;

void write(const fs::path& file, const std::string& text) {
    std::ofstream(file, std::ios::binary) << text;
}

std::string read(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

const std::string kCertificate = "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n";
const std::string kKey = "-----BEGIN PRIVATE KEY-----\nBBBB\n-----END PRIVATE KEY-----\n";

TEST(ConnectionList, SavesChangesAndRemoves) {
    const TestFolder folder;
    const fs::path source = folder.path() / "server.crt";
    write(source, kKey + kCertificate);
    ConnectionList list(folder.path() / "connections");
    EXPECT_TRUE(list.load().connections.empty());
    EXPECT_FALSE(list.selected());

    const auto second =
        list.save({.name = "Склад", .host = " server.local ", .infobase = "store"}, source);
    const auto first = list.save(
        {.name = "Рабочая", .host = "10.0.0.1", .port = 7000, .infobase = "demo"}, source);
    list.select(second);
    fs::remove(source);

    ConnectionList again(folder.path() / "connections");
    const auto loaded = again.load();
    EXPECT_TRUE(loaded.problems.empty());
    ASSERT_EQ(loaded.connections.size(), 2U);
    EXPECT_EQ(loaded.connections[0].id, first);
    EXPECT_EQ(loaded.connections[0].port, 7000);
    EXPECT_EQ(loaded.connections[1].host, "server.local");
    EXPECT_EQ(again.selected(), second);
    // Копия без закрытого ключа, лежит рядом с настройками.
    EXPECT_EQ(read(again.address(loaded.connections[0]).trustedCertificates), kCertificate);

    SavedConnection changed = loaded.connections[0];
    changed.login = "admin";
    changed.infobase = "other";
    EXPECT_EQ(again.save(changed), first);
    EXPECT_EQ(again.load().connections[0].login, "admin");
    EXPECT_EQ(again.load().connections[0].infobase, "other");
    EXPECT_EQ(read(again.address(changed).trustedCertificates), kCertificate);

    again.remove(first);
    ASSERT_EQ(again.load().connections.size(), 1U);
    EXPECT_FALSE(fs::exists(again.address(changed).trustedCertificates));
}

TEST(ConnectionList, RejectsWrongValuesAndKeepsGoodFiles) {
    const TestFolder folder;
    const fs::path certificate = folder.path() / "server.crt";
    const fs::path key = folder.path() / "server.key";
    write(certificate, kCertificate);
    write(key, kKey);
    ConnectionList list(folder.path() / "connections");
    const SavedConnection good{.name = "a", .host = "h", .infobase = "demo"};
    EXPECT_THROW(list.save(good), std::invalid_argument);
    EXPECT_THROW(list.save(good, key), std::invalid_argument);
    EXPECT_THROW(list.save(good, folder.path() / "нет такого"), std::runtime_error);
    for (const SavedConnection& wrong :
         {SavedConnection{.name = " ", .host = "h", .infobase = "demo"},
          SavedConnection{.name = "a", .host = "", .infobase = "demo"},
          SavedConnection{.name = "a", .host = "h", .port = 0, .infobase = "demo"},
          SavedConnection{.name = "a\nport = 1", .host = "h", .infobase = "demo"}}) {
        EXPECT_THROW(list.save(wrong, certificate), std::invalid_argument);
    }
    // Ничего из отвергнутого не записано.
    EXPECT_TRUE(list.load().connections.empty());

    list.save(good, certificate);
    write(folder.path() / "connections" / "01890000-0000-7000-8000-000000000001.conf", "мусор");
    const auto loaded = list.load();
    EXPECT_EQ(loaded.connections.size(), 1U);
    EXPECT_EQ(loaded.problems.size(), 1U);
}

// Имя пользователя ОС, а с ним и каталог настроек, бывают русскими.
TEST(ConnectionList, ConnectsWithCopyInFolderWithRussianName) {
    const TestFolder folder;
    const StubServer server(StubReply::Refuse);
    ConnectionList list(folder.path() / fs::path(u8"Пользователь Ёж"));
    const auto id = list.save(
        {.name = "a", .host = "127.0.0.1", .port = server.address().port, .infobase = "demo"},
        server.address().trustedCertificates);
    const auto loaded = list.load();
    ASSERT_EQ(loaded.connections.size(), 1U);
    EXPECT_EQ(loaded.connections[0].id, id);
    ServerConnection connection(list.address(loaded.connections[0]));
    EXPECT_FALSE(connection.serverInfo().platformVersion.empty());
}

} // namespace
