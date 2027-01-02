# Клиентская часть модуля для тестов (D-149). Общая часть - в kernel/tests, серверная - в
# server/tests.
add_library(platform_sample_module_client SHARED
    sample/SampleForms.cpp
    sample/SampleForms.hpp
)
set_target_properties(platform_sample_module_client PROPERTIES AUTOMOC ON)
target_link_libraries(platform_sample_module_client PRIVATE platform::ui)
platform_set_warnings(platform_sample_module_client)
platform_enable_sanitizers(platform_sample_module_client)
platform_add_client_module(sample platform_sample_module_client)

# Окна без экрана (D-151), на обеих ОС.
platform_add_test(
    NAME platform_ui_tests
    SOURCES
        CatalogMenuTest.cpp
        ConnectionListWindowTest.cpp
        ListViewTest.cpp
        MainWindowTest.cpp
        ModuleFormsTest.cpp
        QtExecutorTest.cpp
        SessionDialogTest.cpp
        TestMain.cpp
        ValueFormatTest.cpp
        Waiting.hpp
    LIBS
        platform_desktop_core
        platform::transport
        OpenSSL::SSL
        OpenSSL::Crypto
)
platform_asio_sources(ConnectionListWindowTest.cpp)
set(testPrograms platform_ui_tests)

# Окна вместе с работающим сервером.
if(PLATFORM_BUILD_SERVER)
    platform_add_test(
        NAME platform_desktop_tests
        SOURCES
            DesktopTest.cpp
            WorkAreaTest.cpp
            TestMain.cpp
            WindowTest.hpp
        LIBS
            platform_desktop_core
            platform::server_core
            platform::transport
    )
    platform_asio_sources(DesktopTest.cpp WorkAreaTest.cpp)
    target_include_directories(platform_desktop_tests PRIVATE
        "${PROJECT_SOURCE_DIR}/server/tests"
        "${PROJECT_SOURCE_DIR}/storage/tests"
    )
    list(APPEND testPrograms platform_desktop_tests)
endif()

# Qt без экрана в Windows сам шрифтов не находит и рисует вместо букв квадраты.
set(testFonts "")
if(WIN32)
    file(TO_CMAKE_PATH "$ENV{SystemRoot}/Fonts" testFonts)
endif()
foreach(program IN LISTS testPrograms)
    platform_test_modules(${program})
    # ListSource.hpp, StubServer.hpp, TestCertificate.hpp, TestFolder.hpp.
    target_include_directories(${program} PRIVATE "${PROJECT_SOURCE_DIR}/client/tests")
    target_compile_definitions(${program} PRIVATE
        PLATFORM_TEST_FONTS="${testFonts}"
        PLATFORM_TEST_SCREENSHOTS="${CMAKE_BINARY_DIR}/screenshots"
    )
endforeach()
