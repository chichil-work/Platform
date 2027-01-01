#include "TestFolder.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/ModuleEntry.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/passport/ModuleCatalog.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using platform::client::test::TestFolder;
using platform::kernel::DynamicLibrary;
using platform::kernel::KernelError;
using platform::kernel::Module;
using platform::passport::CatalogModule;
using platform::passport::Host;
using platform::passport::kPassportFile;
using platform::passport::openLibrary;
using platform::passport::PassportError;
using platform::passport::readCatalog;
using platform::passport::Version;

namespace {

const std::string kLibrary = "это не библиотека\n";
// sha256sum от kLibrary.
const std::string kLibraryHash = "de1738e1882970dd3230b73d18d4833e9de559d3aa658dc5d227e2fe051dc7b8";

const Host kHost{.version = {{1, 4, 0}}, .sharedKey = "kernel:aa compiler:gnu-13"};

struct Written {
    std::string requirements = "platform >=1.4 <2";
    std::string version = "1.0.0";
    std::string key = kHost.sharedKey;
    std::string library = kLibrary;
    std::string extra = {};
};

// Модуль, библиотека которого - просто текст: попытка загрузить его дала бы ошибку загрузки, а не
// причину из паспорта. Поэтому причина из паспорта и значит, что код модуля не запускался.
void write(const TestFolder& folder, const std::string& name, const Written& written) {
    const std::filesystem::path module = folder.path() / name;
    std::filesystem::create_directories(module);
    std::ofstream(module / "library.bin", std::ios::binary) << written.library;
    std::ofstream(module / kPassportFile)
        << "format = 1\nname = " << name << "\nversion = " << written.version
        << "\nrequires = " << written.requirements << "\nheaders = " << name << "1\n"
        << "shared_key = " << written.key
        << "\nshared_library = library.bin\nshared_sha256 = " << kLibraryHash << '\n'
        << written.extra;
}

// Все причины одного модуля через "; ".
std::string problemsOf(const std::vector<CatalogModule>& catalog, const std::string& name) {
    const auto found =
        std::find_if(catalog.begin(), catalog.end(),
                     [&name](const CatalogModule& module) { return module.name == name; });
    if (found == catalog.end()) {
        return "модуля нет";
    }
    std::string text;
    for (const std::string& problem : found->problems) {
        text += (text.empty() ? "" : "; ") + problem;
    }
    return text;
}

} // namespace

TEST(ModuleCatalog, ExplainsWhatDoesNotFit) {
    const TestFolder folder;
    // Годные. Зависимость по алфавиту позже зависящего.
    write(folder, "acme",
          {.requirements = "platform >=1, trade >=2 <3", .extra = "built_with = trade:trade1\n"});
    write(folder, "trade", {.version = "2.1.0"});
    // Негодные сами по себе.
    write(folder, "alien", {.key = "kernel:bb compiler:gnu-15"});
    write(folder, "broken", {.library = "этот файл испортили\n"});
    write(folder, "future", {.requirements = "platform >=2"});
    write(folder, "renamed", {});
    std::filesystem::rename(folder.path() / "renamed", folder.path() / "copy");
    std::filesystem::create_directories(folder.path() / "empty");
    write(folder, "lost", {});
    std::filesystem::remove(folder.path() / "lost" / "library.bin");
    // Негодные из-за других модулей.
    write(folder, "addon", {.requirements = "platform, alien"});
    write(folder, "lonely", {.requirements = "platform, nothing >=1"});
    write(folder, "newer", {.requirements = "platform, trade >=3"});
    write(folder, "stale",
          {.requirements = "platform, trade", .extra = "built_with = trade:trade0\n"});
    write(folder, "ring1", {.requirements = "platform, ring2"});
    write(folder, "ring2", {.requirements = "platform, ring1"});
    // Файл в каталоге модулей - не модуль.
    std::ofstream(folder.path() / "readme.txt") << "текст";

    const std::vector<CatalogModule> catalog = readCatalog(folder.path(), kHost);
    ASSERT_EQ(catalog.size(), 14U);
    EXPECT_EQ(catalog[0].name, "trade");
    EXPECT_EQ(catalog[1].name, "acme");
    EXPECT_EQ(problemsOf(catalog, "trade"), "");
    EXPECT_EQ(problemsOf(catalog, "acme"), "");
    EXPECT_EQ(problemsOf(catalog, "alien"),
              "собран не с этой платформой: compiler - gnu-15, у платформы gnu-13; "
              "kernel - bb, у платформы aa");
    EXPECT_EQ(problemsOf(catalog, "broken"),
              "файл library.bin не тот, что в паспорте: повреждён или заменён");
    EXPECT_EQ(problemsOf(catalog, "future"), "нужна platform >=2.0.0, а версия платформы 1.4.0");
    EXPECT_EQ(problemsOf(catalog, "copy"),
              "в паспорте модуль renamed, каталог должен называться так же");
    EXPECT_NE(problemsOf(catalog, "empty").find("нет паспорта"), std::string::npos);
    EXPECT_EQ(problemsOf(catalog, "lost"), "файл library.bin не прочитан");
    EXPECT_EQ(problemsOf(catalog, "addon"), "нужен модуль alien, а он не подходит");
    EXPECT_EQ(problemsOf(catalog, "lonely"), "нужен модуль nothing >=1.0.0, а его нет в каталоге");
    EXPECT_EQ(problemsOf(catalog, "newer"),
              "нужен модуль trade >=3.0.0, а в каталоге версия 2.1.0");
    EXPECT_EQ(problemsOf(catalog, "stale"), "собран с другими заголовками модуля trade: "
                                            "пересоберите его с тем, что в каталоге");
    EXPECT_EQ(problemsOf(catalog, "ring1"), "модули зависят друг от друга по кругу");

    // Серверу нужна и серверная часть.
    Host server = kHost;
    server.serverKey = "storage:cc " + kHost.sharedKey;
    EXPECT_EQ(problemsOf(readCatalog(folder.path(), server), "trade"), "нет серверной части");
    // Паспорт сошёлся, но файл не загружается.
    EXPECT_THROW(openLibrary(catalog[0], catalog[0].passport->shared), KernelError);
    EXPECT_THROW(readCatalog(folder.path() / "nothing", kHost), PassportError);
}

// Клиентскую часть проверяет только программа с окнами, и общей части её негодность не мешает.
TEST(ModuleCatalog, ChecksClientPartSeparately) {
    const TestFolder folder;
    write(folder, "acme",
          {.extra = "client_key = ui:bb\nclient_library = library.bin\nclient_sha256 = " +
                    kLibraryHash + "\n"});
    EXPECT_TRUE(readCatalog(folder.path(), kHost).front().clientProblems.empty());

    Host desktop = kHost;
    desktop.clientKey = "ui:aa";
    const CatalogModule module = readCatalog(folder.path(), desktop).front();
    EXPECT_TRUE(module.problems.empty());
    EXPECT_EQ(module.clientProblems,
              std::vector<std::string>{"собран не с этой платформой: ui - bb, у платформы aa"});
}

// Паспорт, который создала сборка, сходится с программой, а ключ - с тем, что внутри библиотеки.
TEST(ModuleCatalog, OpensBuiltModule) {
    const Host host{.version = Version::parse(platform::kernel::version()).value(),
                    .sharedKey = PLATFORM_KERNEL_BUILD_KEY};
    std::vector<CatalogModule> catalog = readCatalog(PLATFORM_TEST_MODULES, host);
    ASSERT_EQ(catalog.size(), 1U);
    ASSERT_EQ(problemsOf(catalog, "sample"), "");
    EXPECT_EQ(catalog[0].passport->version.toString(), "1.2.0");
    const DynamicLibrary library = openLibrary(catalog[0], catalog[0].passport->shared);
    EXPECT_EQ(
        library.function<const Module*()>("platform_shared_module_sample")()->descriptor().name,
        "sample");

    // Паспорт от другой сборки: в файле ключ не тот.
    catalog[0].passport->shared.buildKey = "kernel:00";
    EXPECT_THROW(openLibrary(catalog[0], catalog[0].passport->shared), PassportError);
}
