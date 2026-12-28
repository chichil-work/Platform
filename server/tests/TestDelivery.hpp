#pragma once

#include "Delivery.hpp"
#include "TestFolder.hpp"
#include <platform/kernel/Version.hpp>
#include <platform/passport/FileHash.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

namespace platform::server::test {

// Поставка из текстовых файлов: сервер, клиенты linux-x86_64 и windows-x86_64 и модуль trade 2.0.0
// у всех. Временный каталог.
class TestDelivery {
public:
    explicit TestDelivery(const std::string& client = "клиент") {
        write("bin/platform_server", "сервер");
        for (const std::string target : {"linux-x86_64", "windows-x86_64"}) {
            write("clients/" + target + "/bin/platform_client", client + ' ' + target);
            write("clients/" + target + "/platform.txt",
                  "version = " + std::string(kernel::version()) + "\nkey = kernel:aa " + target +
                      ":1\n");
        }
        writeSums();
        addModule("lib/modules/trade", "2.0.0", "kernel:bb");
        addModule("clients/linux-x86_64/lib/modules/trade", "2.0.0", "kernel:aa linux-x86_64:1");
        addModule("clients/windows-x86_64/lib/modules/trade", "2.0.0",
                  "kernel:aa windows-x86_64:1");
        installed_.catalog.folder = path("lib/modules");
        installed_.catalog.modules = {{.name = "trade", .version = "2.0.0"}};
    }

    std::filesystem::path path(const std::string& file) const { return folder_.path() / file; }

    void write(const std::string& file, const std::string& text) const {
        std::filesystem::create_directories(path(file).parent_path());
        std::ofstream(path(file), std::ios::binary) << text;
    }

    void addModule(const std::string& folder, const std::string& version,
                   const std::string& key) const {
        const std::string shared = "общая часть " + folder;
        write(folder + "/shared.bin", shared);
        write(folder + "/server.bin", "серверная часть");
        write(folder + "/module.conf",
              "format = 1\nname = " + std::filesystem::path(folder).filename().string() +
                  "\nversion = " + version +
                  "\nrequires = platform\nheaders = aa\nshared_key = " + key +
                  "\nshared_library = shared.bin\nshared_sha256 = " + passport::textSha256(shared) +
                  "\nserver_key = " + key + "\nserver_library = server.bin\nserver_sha256 = " +
                  passport::textSha256("серверная часть") + '\n');
    }

    InstalledModules& installed() { return installed_; }
    Delivery read() const { return readDelivery(folder_.path(), installed_); }

private:
    // Все файлы, которые есть сейчас.
    void writeSums() const {
        std::string sums;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(folder_.path())) {
            if (entry.is_regular_file()) {
                sums += passport::fileSha256(entry.path()).value() + "  " +
                        std::filesystem::relative(entry.path(), folder_.path()).generic_string() +
                        '\n';
            }
        }
        write("SHA256SUMS", sums);
    }

    client::test::TestFolder folder_;
    InstalledModules installed_;
};

} // namespace platform::server::test
