# Тесты без сервера и PostgreSQL, одни и те же для Linux и Windows (D-111). Остальные тесты клиента -
# в server/tests.
platform_add_test(
    NAME platform_client_tests
    SOURCES
        AsyncConnectionTest.cpp
        CatalogTest.cpp
        TabsTest.cpp
        PagedListTest.cpp
        ClientModulesTest.cpp
        ConnectionListTest.cpp
        ConsoleInputTest.cpp
        DraftsTest.cpp
        InstallClientTest.cpp
        ListSource.hpp
        OwnFilesTest.cpp
        SameSchema.hpp
        StubServer.hpp
        TestCertificate.hpp
        TestFolder.hpp
    LIBS
        platform::client_console
        platform::client_core
        platform::transport
)

platform_asio_sources(AsyncConnectionTest.cpp ConnectionListTest.cpp)
platform_test_modules(platform_client_tests)
target_compile_definitions(platform_client_tests PRIVATE PLATFORM_TEST_CMAKE="${CMAKE_COMMAND}")
