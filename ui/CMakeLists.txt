# Окна клиента на Qt Widgets (D-142, D-144, D-145). AUTOMOC - только здесь: остальному проекту Qt не
# нужен.
add_library(platform_ui STATIC
    src/MainWindow.cpp
    src/MainWindow.hpp
    src/QtExecutor.cpp
    src/QtExecutor.hpp
    src/Translations.cpp
    src/Translations.hpp
)
add_library(platform::ui ALIAS platform_ui)

set_target_properties(platform_ui PROPERTIES AUTOMOC ON)
# signals, slots и emit не должны стать макросами рядом с Boost и Protobuf.
target_compile_definitions(platform_ui PUBLIC QT_NO_KEYWORDS)
target_include_directories(platform_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(platform_ui PUBLIC platform::client_core Qt6::Widgets)
platform_set_warnings(platform_ui)
platform_enable_sanitizers(platform_ui)

# WIN32: под Windows рядом с окном не появляется окно консоли.
add_executable(platform_desktop WIN32
    src/main.cpp
)
target_link_libraries(platform_desktop PRIVATE platform::ui)
platform_use_utf8(platform_desktop)
platform_set_warnings(platform_desktop)
platform_enable_sanitizers(platform_desktop)

# Программа ищет .dll рядом с собой, а тесты запускаются ещё до того, как CTest задаст переменные
# среды. Только для каталога сборки: в пакет это не входит.
if(WIN32)
    add_custom_target(platform_qt_files
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:Qt6::Core>" "$<TARGET_FILE:Qt6::Gui>" "$<TARGET_FILE:Qt6::Widgets>"
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        VERBATIM
    )
    add_dependencies(platform_ui platform_qt_files)

    # По qt.conf Qt находит свои модули вывода окон и переводы.
    get_target_property(qmake Qt6::qmake IMPORTED_LOCATION)
    cmake_path(GET qmake PARENT_PATH qtBin)
    cmake_path(GET qtBin PARENT_PATH qtRoot)
    file(WRITE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/qt.conf" "[Paths]\nPrefix = ${qtRoot}\n")
endif()

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
