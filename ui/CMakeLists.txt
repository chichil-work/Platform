# Окна клиента на Qt Widgets (D-142, D-144, D-145). AUTOMOC - только здесь: остальному проекту Qt не
# нужен. Библиотек две: platform_ui - открытая граница с модулями (D-149), platform_desktop_core -
# сами окна. Код сети и Protobuf в разделяемую библиотеку не попадает (D-118).
add_library(platform_ui SHARED
    include/platform/ui/ModuleElement.hpp
    include/platform/ui/ModuleEntry.hpp
    include/platform/ui/ModuleForms.hpp
    src/ModuleElement.cpp
)
add_library(platform::ui ALIAS platform_ui)

set_target_properties(platform_ui PROPERTIES AUTOMOC ON)
# signals, slots и emit не должны стать макросами рядом с Boost и Protobuf.
target_compile_definitions(platform_ui PUBLIC QT_NO_KEYWORDS)
target_include_directories(platform_ui PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(platform_ui PUBLIC platform::kernel Qt6::Widgets)
platform_export_header(platform_ui ui)
platform_build_key(platform_ui ui BASE kernel
    EXTRA "qt:${Qt6_VERSION_MAJOR}.${Qt6_VERSION_MINOR}")
platform_hide_symbols(platform_ui)
platform_set_warnings(platform_ui)
platform_enable_sanitizers(platform_ui)

add_library(platform_desktop_core STATIC
    src/CatalogMenu.cpp
    src/CatalogMenu.hpp
    src/FilterDialog.cpp
    src/FilterDialog.hpp
    src/ListView.cpp
    src/ListView.hpp
    src/ValueFormat.cpp
    src/ValueFormat.hpp
    src/ConnectionForm.cpp
    src/ConnectionForm.hpp
    src/Desktop.cpp
    src/Desktop.hpp
    src/FormModules.cpp
    src/FormModules.hpp
    src/MainWindow.cpp
    src/MainWindow.hpp
    src/QtExecutor.cpp
    src/QtExecutor.hpp
    src/SessionDialog.cpp
    src/SessionDialog.hpp
    src/Translations.cpp
    src/Translations.hpp
    src/WorkArea.cpp
    src/WorkArea.hpp
)
set_target_properties(platform_desktop_core PROPERTIES AUTOMOC ON)
target_include_directories(platform_desktop_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(platform_desktop_core PUBLIC platform::ui platform::client_core)
platform_set_warnings(platform_desktop_core)
platform_enable_sanitizers(platform_desktop_core)

# WIN32: под Windows рядом с окном не появляется окно консоли.
add_executable(platform_desktop WIN32
    src/main.cpp
)
target_link_libraries(platform_desktop PRIVATE platform_desktop_core)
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
