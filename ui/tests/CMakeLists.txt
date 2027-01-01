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
        MainWindowTest.cpp
        ModuleFormsTest.cpp
        QtExecutorTest.cpp
        TestMain.cpp
    LIBS
        platform_desktop_core
)
platform_test_modules(platform_ui_tests)
# TestFolder.hpp.
target_include_directories(platform_ui_tests PRIVATE "${PROJECT_SOURCE_DIR}/client/tests")

# Qt без экрана в Windows сам шрифтов не находит и рисует вместо букв квадраты.
set(testFonts "")
if(WIN32)
    file(TO_CMAKE_PATH "$ENV{SystemRoot}/Fonts" testFonts)
endif()
target_compile_definitions(platform_ui_tests PRIVATE
    PLATFORM_TEST_FONTS="${testFonts}"
    PLATFORM_TEST_SCREENSHOTS="${CMAKE_BINARY_DIR}/screenshots"
)
