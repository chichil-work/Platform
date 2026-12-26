#include "Settings.hpp"

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <utility>
#include <vector>

using platform::server::loadSettings;
using platform::server::parseSettings;
using platform::server::Settings;
using platform::server::SettingsError;
using platform::server::SettingsFile;
using platform::server::takeSettingsFile;

TEST(Settings, ReadsFileAndNamesWrongLine) {
    std::istringstream text("# PostgreSQL\n\n"
                            "  postgres = host=db.local user=platform  \n"
                            "pool_size=8\n"
                            "port = 7431\n"
                            "certificate = server.crt\n"
                            "key = server.key\n"
                            "log = server.log\n"
                            "modules_dir = /opt/modules\n");
    const Settings settings = parseSettings(text, "server.conf");
    EXPECT_EQ(settings.postgres, "host=db.local user=platform");
    EXPECT_EQ(settings.poolSize, 8U);
    EXPECT_TRUE(settings.loaded);
    EXPECT_EQ(settings.network.address, "0.0.0.0");
    EXPECT_EQ(settings.network.port, 7431);
    EXPECT_TRUE(settings.network.enabled());
    EXPECT_EQ(settings.network.key, "server.key");
    EXPECT_EQ(settings.log, "server.log");
    EXPECT_EQ(settings.modulesDir, "/opt/modules");

    const std::vector<std::pair<std::string, std::string>> wrong = {
        {"postgres\n", "server.conf:1: "},
        {"# порт\nprot = 5432\n", "server.conf:2: "},
        {"pool_size = 0\n", "server.conf:1: "},
        {"pool_size = 101\n", "server.conf:1: "},
        {"pool_size = x\n", "server.conf:1: "},
        {"port = 65536\n", "server.conf:1: "},
        {"certificate = server.crt\n", "server.conf: "},
        {"postgres = a\npostgres = b\n", "server.conf:2: "},
        {"postgres = host=db.local password=secret\n", "server.conf:1: "},
    };
    for (const auto& [content, prefix] : wrong) {
        std::istringstream wrongText(content);
        try {
            parseSettings(wrongText, "server.conf");
            ADD_FAILURE() << content;
        } catch (const SettingsError& error) {
            EXPECT_EQ(std::string(error.what()).rfind(prefix, 0), 0U) << error.what();
        }
    }

    std::vector<std::string> arguments = {"--config", "/nonexistent/server.conf", "run"};
    const SettingsFile file = takeSettingsFile(arguments);
    EXPECT_EQ(arguments, std::vector<std::string>{"run"});
    // Явно заданного файла нет - ошибка, файла по умолчанию нет - значения по умолчанию.
    EXPECT_THROW(loadSettings(file), SettingsError);
    EXPECT_FALSE(loadSettings({file.path, false}).loaded);
    std::vector<std::string> noPath = {"--config"};
    EXPECT_THROW(takeSettingsFile(noPath), SettingsError);
}
