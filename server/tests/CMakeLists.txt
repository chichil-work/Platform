platform_add_test(
    NAME platform_server_tests
    SOURCES
        CommandLineTest.cpp
        ConnectionPoolTest.cpp
        InfobaseManagerTest.cpp
        InstalledModulesTest.cpp
        SettingsTest.cpp
        TradeUpgradeTest.cpp
    LIBS
        platform::server_core
        platform::trade
)

# Временные базы для тестов: TestDatabase.hpp.
target_include_directories(platform_server_tests PRIVATE "${PROJECT_SOURCE_DIR}/storage/tests")
