# Окна без экрана (D-151), на обеих ОС.
platform_add_test(
    NAME platform_ui_tests
    SOURCES
        MainWindowTest.cpp
        QtExecutorTest.cpp
        TestMain.cpp
    LIBS
        platform::ui
)

# Qt без экрана в Windows сам шрифтов не находит и рисует вместо букв квадраты.
set(testFonts "")
if(WIN32)
    file(TO_CMAKE_PATH "$ENV{SystemRoot}/Fonts" testFonts)
endif()
target_compile_definitions(platform_ui_tests PRIVATE
    PLATFORM_TEST_FONTS="${testFonts}"
    PLATFORM_TEST_SCREENSHOTS="${CMAKE_BINARY_DIR}/screenshots"
)
