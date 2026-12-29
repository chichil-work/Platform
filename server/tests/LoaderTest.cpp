#include "RunningServer.hpp"
#include "SameModules.hpp"
#include "TestDelivery.hpp"
#include "TestFolder.hpp"
#include <platform/kernel/SchemaBuilder.hpp>

#include <gtest/gtest.h>
#include <sys/wait.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <string>
#include <utility>

using platform::client::test::TestFolder;
using platform::server::Configuration;
using platform::server::Delivery;
using platform::server::InfobaseManager;
using platform::server::NetworkTimeouts;
using platform::server::test::RunningServer;
using platform::server::test::SameModules;
using platform::server::test::TestCertificate;
using platform::server::test::TestDelivery;
using platform::storage::DatabaseEngine;
using platform::storage::DatabaseServer;

namespace {

struct Finished {
    int code;
    std::string output;
};

Finished run(const std::string& command) {
    Finished result{-1, {}};
    FILE* const pipe = popen(command.c_str(), "r");
    if (pipe == nullptr) {
        return result;
    }
    std::array<char, 256> buffer{};
    while (fgets(buffer.data(), static_cast<int>(buffer.size()), pipe) != nullptr) {
        result.output += buffer.data();
    }
    const int status = pclose(pipe);
    result.code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return result;
}

} // namespace

// Программа platform с настоящим сервером (D-121). Клиент в поставке - скрипт, который печатает
// свои аргументы. Один раз он просит запустить его снова (D-141): если рядом есть файл restart.
TEST(Loader, InstallsAndRunsClientOfServer) {
    const auto manager = [] {
        return InfobaseManager(
            DatabaseServer::create(DatabaseEngine::PostgreSql, "host=/nonexistent"),
            std::make_unique<SameModules>(
                Configuration{platform::kernel::SchemaBuilder().build(), {}}));
    };
    const TestDelivery delivery("#!/bin/sh\nprintf '[%s]' \"$@\"\n"
                                "rm \"$XDG_DATA_HOME/restart\" 2>/dev/null && exit 75\nexit 7 #");
    const RunningServer server(manager(), {}, NetworkTimeouts{}, nullptr,
                               std::make_shared<TestCertificate>(),
                               std::make_shared<const Delivery>(delivery.read()));
    const TestFolder home;
    const auto command = [&home](const RunningServer& target) {
        const auto address = target.address();
        return "XDG_DATA_HOME='" + home.path().string() + "' '" PLATFORM_TEST_LOADER "' connect " +
               address.host + ' ' + std::to_string(address.port) + " '" +
               address.trustedCertificates + "' demo 'два слова' 2>/dev/null";
    };
    const std::string expected = "[connect][127.0.0.1][" + std::to_string(server.port()) + "][" +
                                 server.address().trustedCertificates + "][demo][два слова]";

    // Два загрузчика сразу.
    std::future<Finished> other = std::async(std::launch::async, run, command(server));
    for (const Finished& finished : {run(command(server)), other.get()}) {
        EXPECT_EQ(finished.code, 7);
        EXPECT_EQ(finished.output, expected);
    }
    const std::string version = delivery.read().find("linux-x86_64")->version;
    EXPECT_TRUE(std::filesystem::exists(home.path() / "platform" / "versions" / version / "lib" /
                                        "modules" / "trade" / "module.conf"));

    std::ofstream(home.path() / "restart") << "да";
    const Finished restarted = run(command(server));
    EXPECT_EQ(restarted.code, 7);
    EXPECT_EQ(restarted.output, expected + expected);

    const RunningServer withoutDelivery(manager());
    const Finished refused = run(command(withoutDelivery) + " 2>&1");
    EXPECT_EQ(refused.code, 1);
    EXPECT_NE(refused.output.find("клиентов не раздаёт"), std::string::npos) << refused.output;
}
