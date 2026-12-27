#include "TestFolder.hpp"
#include <platform/client/ClientModules.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using platform::client::loadClientModules;
using platform::client::schemaFrom;
using platform::client::ServerError;
using platform::client::test::TestFolder;
using platform::protocol::ErrorCode;

// Схема базы - только из модулей, которые назвал сервер. Негодный модуль мешает лишь той базе,
// которой он нужен, и ошибка говорит, что с ним не так.
TEST(ClientModules, SchemaOfInfobaseOrReason) {
    const auto sample = schemaFrom(loadClientModules(PLATFORM_TEST_MODULES));
    EXPECT_NE(sample({"platform", "sample"}).find("sample_product"), nullptr);
    EXPECT_EQ(sample({"platform"}).find("sample_product"), nullptr);

    // Паспорт на месте, а библиотеку заменили.
    const TestFolder folder;
    const std::filesystem::path broken = folder.path() / "sample";
    std::filesystem::copy(std::filesystem::path(PLATFORM_TEST_MODULES) / "sample", broken);
    for (const auto& entry : std::filesystem::directory_iterator(broken)) {
        if (entry.path().extension() != ".conf") {
            std::ofstream(entry.path()) << "не библиотека";
        }
    }
    const auto schemaOf = schemaFrom(loadClientModules(folder.path()));
    EXPECT_NE(schemaOf({"platform"}).find("platform_user"), nullptr);
    try {
        schemaOf({"platform", "sample", "acme"});
        ADD_FAILURE() << "отказа нет";
    } catch (const ServerError& error) {
        const std::string text = error.what();
        EXPECT_EQ(error.code(), ErrorCode::SchemaMismatch);
        EXPECT_NE(text.find("модуль sample не загружен: файл "), std::string::npos) << text;
        EXPECT_NE(text.find("модуля acme нет в каталоге " + folder.path().string()),
                  std::string::npos)
            << text;
    }
}
