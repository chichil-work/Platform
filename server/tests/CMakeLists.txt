platform_add_test(
    NAME platform_server_tests
    SOURCES
        AsyncConnectionTest.cpp
        CommandLineTest.cpp
        ConnectionPoolTest.cpp
        ConsoleClientTest.cpp
        InfobaseManagerTest.cpp
        InstalledModulesTest.cpp
        NetworkServerTest.cpp
        PasswordTest.cpp
        SettingsTest.cpp
        TradeUpgradeTest.cpp
        WorkspaceTest.cpp
    LIBS
        platform::client_console
        platform::client_core
        platform::server_core
        platform::trade
        platform::transport
)

platform_asio_sources(AsyncConnectionTest.cpp ConsoleClientTest.cpp NetworkServerTest.cpp
    WorkspaceTest.cpp)

# TestCertificate.hpp и TestFolder.hpp; временные базы для тестов: TestDatabase.hpp.
target_include_directories(platform_server_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/client/tests"
    "${PROJECT_SOURCE_DIR}/storage/tests"
)
