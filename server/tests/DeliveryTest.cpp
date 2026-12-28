#include "Delivery.hpp"

#include "CommandLine.hpp"
#include "TestDelivery.hpp"
#include <platform/passport/FileHash.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

using platform::server::checkDelivery;
using platform::server::DeliveredClient;
using platform::server::DeliveredFile;
using platform::server::Delivery;
using platform::server::test::TestDelivery;

namespace {

using Lines = std::vector<std::string>;

Lines pathsOf(const DeliveredClient& client) {
    Lines paths;
    for (const DeliveredFile& file : client.files) {
        paths.push_back(file.path);
    }
    return paths;
}

} // namespace

// Клиент получает только своё и без серверной части модулей. Две сборки с одним номером
// различаются, в том числе если другой только сервер (D-139).
TEST(Delivery, ListsFilesOfClients) {
    const TestDelivery folder;
    // Чего нет в SHA256SUMS, то не раздаётся.
    folder.write("clients/linux-x86_64/server.conf", "чужое");
    const Delivery delivery = folder.read();
    EXPECT_EQ(delivery.problems, Lines{});
    EXPECT_EQ(delivery.warnings, Lines{});
    ASSERT_EQ(delivery.clients.size(), 2U);
    EXPECT_EQ(delivery.find("macos"), nullptr);
    const DeliveredClient* client = delivery.find("linux-x86_64");
    ASSERT_NE(client, nullptr);
    EXPECT_EQ(pathsOf(*client), (Lines{"bin/platform_client", "lib/modules/trade/module.conf",
                                       "lib/modules/trade/shared.bin", "platform.txt"}));
    EXPECT_EQ(client->files[0].size,
              std::filesystem::file_size(folder.path("clients/linux-x86_64/bin/platform_client")));
    EXPECT_EQ(delivery.files.at(platform::passport::fromHex(client->files[0].sha256)),
              folder.path("clients/linux-x86_64/bin/platform_client"));
    // Хеш списка тот же, что у sha256sum от его строк.
    std::string text;
    for (const DeliveredFile& file : client->files) {
        text += file.sha256 + "  " + file.path + '\n';
    }
    EXPECT_EQ(client->hash, platform::passport::textSha256(text));

    EXPECT_EQ(TestDelivery().read().version, delivery.version);
    const Delivery other = TestDelivery("другой клиент").read();
    EXPECT_NE(other.version, delivery.version);
    EXPECT_NE(other.find("linux-x86_64")->version, client->version);
    folder.write("lib/modules/trade/server.bin", "новая серверная часть");
    EXPECT_NE(folder.read().version, delivery.version);
    EXPECT_EQ(folder.read().find("linux-x86_64")->version, client->version);
}

TEST(Delivery, NamesDamagedFiles) {
    namespace fs = std::filesystem;
    {
        SCOPED_TRACE("сборка разработчика");
        TestDelivery folder;
        fs::remove(folder.path("SHA256SUMS"));
        EXPECT_EQ(folder.read().problems, Lines{"нет файла SHA256SUMS"});
        fs::remove_all(folder.path("clients"));
        const Delivery delivery = folder.read();
        EXPECT_EQ(delivery.problems, Lines{});
        EXPECT_EQ(delivery.version, "");
    }
    {
        SCOPED_TRACE("файлы платформы");
        const TestDelivery folder;
        folder.write("bin/platform_server", "сервеР");
        fs::remove(folder.path("clients/linux-x86_64/bin/platform_client"));
        const fs::path linked = folder.path("clients/windows-x86_64/bin/platform_client");
        fs::rename(linked, folder.path("moved"));
        fs::create_symlink(folder.path("moved"), linked);
        const Delivery delivery = folder.read();
        EXPECT_EQ(delivery.problems,
                  (Lines{"файл bin/platform_server испорчен или заменён",
                         "нет файла clients/linux-x86_64/bin/platform_client",
                         "нет файла clients/windows-x86_64/bin/platform_client"}));
        EXPECT_TRUE(delivery.clients.empty());
        EXPECT_TRUE(delivery.files.empty());
        std::ostringstream output;
        EXPECT_EQ(checkDelivery(delivery, output), 1);
        EXPECT_NE(output.str().find("bin/platform_server испорчен"), std::string::npos);
    }
    {
        SCOPED_TRACE("путь за пределами поставки");
        const TestDelivery folder;
        folder.write("SHA256SUMS", std::string(64, 'a') + "  ../secret\n");
        ASSERT_EQ(folder.read().problems.size(), 1U);
        EXPECT_NE(folder.read().problems[0].find("непонятная строка"), std::string::npos);
    }
    {
        SCOPED_TRACE("модули клиентов");
        TestDelivery folder;
        folder.write("clients/linux-x86_64/lib/modules/trade/shared.bin", "испорчен");
        folder.addModule("clients/windows-x86_64/lib/modules/trade", "1.0.0",
                         "kernel:aa windows-x86_64:1");
        folder.installed().catalog.modules.push_back({.name = "acme", .version = "1.0.0"});
        folder.addModule("lib/modules/acme", "1.0.0", "kernel:bb");
        const Delivery delivery = folder.read();
        EXPECT_EQ(delivery.problems, Lines{});
        EXPECT_EQ(delivery.warnings,
                  (Lines{"клиент linux-x86_64, модуль trade: файл shared.bin не тот, что в "
                         "паспорте: повреждён или заменён",
                         "клиент linux-x86_64, модуль acme: его нет, а у сервера есть",
                         "клиент windows-x86_64, модуль trade: версия 1.0.0, а у сервера 2.0.0",
                         "клиент windows-x86_64, модуль acme: его нет, а у сервера есть"}));
        EXPECT_EQ(pathsOf(*delivery.find("linux-x86_64")),
                  (Lines{"bin/platform_client", "platform.txt"}));
    }
}
