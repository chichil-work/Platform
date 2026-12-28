platform_add_test(
    NAME platform_server_tests
    SOURCES
        AsyncConnectionTest.cpp
        CommandLineTest.cpp
        CommitChangesTest.cpp
        ConfiguredModulesTest.cpp
        ConnectionPoolTest.cpp
        ConsoleClientTest.cpp
        DeliveryTest.cpp
        InfobaseManagerTest.cpp
        InstalledModulesTest.cpp
        LoaderTest.cpp
        NetworkServerTest.cpp
        PasswordTest.cpp
        SettingsTest.cpp
        WorkspaceTest.cpp
    LIBS
        platform::client_console
        platform::client_core
        platform::server_core
        platform::transport
)

platform_asio_sources(AsyncConnectionTest.cpp ConfiguredModulesTest.cpp ConsoleClientTest.cpp LoaderTest.cpp
    NetworkServerTest.cpp WorkspaceTest.cpp)

# Серверная часть модуля для тестов, общая - в kernel/tests/sample.
add_library(platform_sample_server SHARED sample/SampleServerModule.cpp)
target_link_libraries(platform_sample_server PRIVATE platform::storage platform_sample_module)
platform_set_warnings(platform_sample_server)
platform_enable_sanitizers(platform_sample_server)
platform_add_server_module(sample platform_sample_server)
platform_test_modules(platform_server_tests)
platform_test_loads(platform_server_tests platform_loader PLATFORM_TEST_LOADER)

# TestCertificate.hpp и TestFolder.hpp; временные базы для тестов: TestDatabase.hpp.
target_include_directories(platform_server_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/client/tests"
    "${PROJECT_SOURCE_DIR}/storage/tests"
)
