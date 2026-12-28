#include "OwnFiles.hpp"

#include "TestFolder.hpp"
#include <platform/passport/FileHash.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using platform::client::DeliveryFile;
using platform::client::differentFile;
using platform::client::test::TestFolder;

// Клиент работает, только если он весь из поставки сервера (D-139).
TEST(OwnFiles, NamesFirstDifferentFile) {
    const TestFolder folder;
    std::filesystem::create_directories(folder.path() / "bin");
    const std::vector<std::string> paths = {"bin/client", "модуль.conf"};
    std::vector<DeliveryFile> files;
    for (const std::string& path : paths) {
        std::ofstream(folder.path() / std::u8string(path.begin(), path.end()), std::ios::binary)
            << path;
        files.push_back(
            {path, path.size(), platform::passport::fromHex(platform::passport::textSha256(path))});
    }
    std::ofstream(folder.path() / "extra.txt") << "лишний файл не мешает";
    EXPECT_EQ(differentFile(folder.path(), files), std::nullopt);

    std::filesystem::remove(folder.path() / std::u8string(u8"модуль.conf"));
    EXPECT_EQ(differentFile(folder.path(), files), "модуль.conf");
    std::ofstream(folder.path() / "bin" / "client", std::ios::binary) << "другой";
    EXPECT_EQ(differentFile(folder.path(), files), "bin/client");
}
