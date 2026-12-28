#include "InstallClient.hpp"

#include "RunProgram.hpp"
#include "TestFolder.hpp"
#include <platform/passport/FileHash.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using platform::client::ConnectionError;
using platform::client::DeliveryFile;
using platform::client::installClient;
using platform::client::runProgram;
using platform::client::ServerInfo;
using platform::client::test::TestFolder;

namespace {

namespace fs = std::filesystem;

using Files = std::map<std::string, std::string>;

// Сервер, который раздаёт клиента частями по 4 байта. Что у него скачали, помнит.
class Source {
public:
    Source(std::string version, Files files) {
        info_.clientVersion = std::move(version);
        for (const auto& [path, text] : files) {
            const std::string hash =
                platform::passport::fromHex(platform::passport::textSha256(text));
            info_.files.push_back({path, text.size(), hash});
            texts_[hash] = text;
        }
    }

    fs::path install(const fs::path& versions) {
        return installClient(
            versions, info_,
            [this](const DeliveryFile& file, std::uint64_t offset) {
                if (parts == failAt) {
                    throw ConnectionError("обрыв");
                }
                ++parts;
                std::string part = texts_.at(file.sha256).substr(offset, 4);
                return damaged ? std::string(part.size(), '?') : part;
            },
            [](const std::string&) {});
    }

    std::atomic<int> parts = 0;
    int failAt = -1;
    bool damaged = false;

private:
    ServerInfo info_;
    std::map<std::string, std::string> texts_;
};

std::string textOf(const fs::path& path) {
    std::string text(static_cast<std::size_t>(fs::file_size(path)), '\0');
    std::ifstream(path, std::ios::binary)
        .read(text.data(), static_cast<std::streamsize>(text.size()));
    return text;
}

void write(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}

} // namespace

// Каталог версии появляется, только когда в нём всё цело (D-121).
TEST(InstallClient, OnlyCompleteVersionGetsItsName) {
    const TestFolder folder;
    Source source("1.0.0-aa", {{"bin/client", "0123456789"}, {"platform.txt", "text"}});
    const fs::path version = folder.path() / "1.0.0-aa";
    const fs::path unfinished = folder.path() / "1.0.0-aa.part" / "bin" / "client";
    {
        SCOPED_TRACE("обрыв, потом продолжение с того же места");
        source.failAt = 2;
        EXPECT_THROW(source.install(folder.path()), ConnectionError);
        EXPECT_FALSE(fs::exists(version));
        EXPECT_EQ(textOf(unfinished), "01234567");
        source.failAt = -1;
        EXPECT_EQ(source.install(folder.path()), version);
        EXPECT_EQ(source.parts, 4);
        EXPECT_EQ(textOf(version / "bin" / "client"), "0123456789");
        EXPECT_FALSE(fs::exists(folder.path() / "1.0.0-aa.part"));
        EXPECT_NE(fs::status(version / "bin" / "client").permissions() & fs::perms::owner_exec,
                  fs::perms::none);
    }
    fs::remove_all(version);
    {
        SCOPED_TRACE("сервер отдаёт не то");
        source.damaged = true;
        EXPECT_THROW(source.install(folder.path()), std::runtime_error);
        EXPECT_FALSE(fs::exists(version));
        source.damaged = false;
    }
    {
        SCOPED_TRACE("испорчено то, что уже скачано");
        write(unfinished, "????");
        EXPECT_EQ(textOf(source.install(folder.path()) / "bin" / "client"), "0123456789");
    }
    for (const char* path : {"../client", "bin/../../client", "/client"}) {
        SCOPED_TRACE(path);
        Source foreign("1.0.0-bb", {{path, "text"}});
        EXPECT_THROW(foreign.install(folder.path()), std::runtime_error);
        EXPECT_EQ(foreign.parts, 0);
    }
}

// Одно и то же дважды не скачивается (D-071, D-121).
TEST(InstallClient, KeepsVersionsAndReusesFiles) {
    const TestFolder folder;
    Source first("1.0.0-aa", {{"bin/client", "one"}, {"bin/library", "same"}});
    Source second("1.0.1-bb", {{"bin/client", "two"}, {"bin/library", "same"}});
    const fs::path previous = first.install(folder.path());
    fs::create_directories(folder.path() / "0.9.0-cc.part");
    const fs::path current = second.install(folder.path());
    EXPECT_EQ(second.parts, 1);
    EXPECT_EQ(textOf(current / "bin" / "client"), "two");
    EXPECT_EQ(textOf(current / "bin" / "library"), "same");
    EXPECT_FALSE(fs::exists(folder.path() / "0.9.0-cc.part"));

    first.parts = 0;
    EXPECT_EQ(first.install(folder.path()), previous);
    EXPECT_EQ(first.parts, 0);
    EXPECT_EQ(textOf(previous / "bin" / "client"), "one");

    // Испорченная версия чинится, и скачивается только испорченное.
    write(previous / "bin" / "client", "bad");
    EXPECT_EQ(first.install(folder.path()), previous);
    EXPECT_EQ(first.parts, 1);
    EXPECT_EQ(textOf(previous / "bin" / "client"), "one");
    EXPECT_FALSE(fs::exists(folder.path() / "1.0.0-aa.old"));
}

TEST(InstallClient, TwoLoadersDownloadOnce) {
    const TestFolder folder;
    Source source("1.0.0-aa", {{"bin/client", std::string(400, 'x')}});
    const auto install = [&] { return source.install(folder.path()); };
    std::future<fs::path> other = std::async(std::launch::async, install);
    EXPECT_EQ(install(), folder.path() / "1.0.0-aa");
    EXPECT_EQ(other.get(), folder.path() / "1.0.0-aa");
    EXPECT_EQ(source.parts, 100);
}

TEST(RunProgram, PassesArgumentsAndExitCode) {
    const TestFolder folder;
    // Кавычки и обратная черта на конце - самое трудное для командной строки Windows.
    const fs::path script = folder.path() / u8"скрипт с пробелом.cmake";
    write(script, "if(NOT CMAKE_ARGV3 STREQUAL [[a \"b\" \\]] OR NOT CMAKE_ARGV4 STREQUAL [[]])\n"
                  "message(FATAL_ERROR \"${CMAKE_ARGV3}\")\nendif()\n");
    const std::u8string path = script.u8string();
    const std::string text(path.begin(), path.end());
    EXPECT_EQ(runProgram(PLATFORM_TEST_CMAKE, {"-P", text, "a \"b\" \\", ""}), 0);
    EXPECT_EQ(runProgram(PLATFORM_TEST_CMAKE, {"-P", text, "a"}), 1);
    EXPECT_THROW(runProgram(folder.path() / "absent", {}), std::runtime_error);
}
