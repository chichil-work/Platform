# Подключает GoogleTest и даёт функцию platform_add_test.
# Доступные после подключения цели: GTest::gtest_main и GTest::gmock.

find_package(GTest 1.11 CONFIG QUIET)

if(GTest_FOUND)
    if(NOT TARGET GTest::gtest_main OR NOT TARGET GTest::gmock)
        # Скачать вторую копию нельзя: её цели совпали бы по именам с уже найденными.
        message(FATAL_ERROR
            "Системный GoogleTest найден, но неполный: нет GTest::gtest_main или GTest::gmock. "
            "Установите пакеты libgtest-dev и libgmock-dev (Debian/Ubuntu).")
    endif()
    message(STATUS "GoogleTest: системный пакет, версия ${GTest_VERSION}")
elseif(PLATFORM_FETCH_DEPENDENCIES)
    message(STATUS "GoogleTest: системный пакет не найден, скачивание через FetchContent")

    include(FetchContent)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK ON CACHE BOOL "" FORCE)
    FetchContent_Declare(googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.15.2
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(googletest)

    # Заголовки сторонней библиотеки помечаются системными, чтобы наши строгие
    # предупреждения не срабатывали внутри них.
    foreach(gtestTarget IN ITEMS gtest gtest_main gmock gmock_main)
        get_target_property(gtestIncludes ${gtestTarget} INTERFACE_INCLUDE_DIRECTORIES)
        if(gtestIncludes)
            set_target_properties(${gtestTarget} PROPERTIES
                INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${gtestIncludes}")
        endif()
    endforeach()

    foreach(gtestTarget IN ITEMS gtest_main gmock)
        if(NOT TARGET GTest::${gtestTarget})
            add_library(GTest::${gtestTarget} ALIAS ${gtestTarget})
        endif()
    endforeach()
else()
    message(FATAL_ERROR
        "GoogleTest не найден, а скачивание выключено (PLATFORM_FETCH_DEPENDENCIES=OFF). "
        "Установите пакеты libgtest-dev и libgmock-dev (Debian/Ubuntu).")
endif()

include(GoogleTest)

# platform_add_test(
#     NAME    <имя исполняемого файла теста>
#     SOURCES <файлы...>
#     LIBS    <цели для линковки...>
# )
function(platform_add_test)
    cmake_parse_arguments(PARSE_ARGV 0 ARG "" "NAME" "SOURCES;LIBS")

    if(NOT ARG_NAME)
        message(FATAL_ERROR "platform_add_test: не задан NAME")
    endif()
    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "platform_add_test(${ARG_NAME}): не заданы SOURCES")
    endif()
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "platform_add_test(${ARG_NAME}): неизвестные аргументы: ${ARG_UNPARSED_ARGUMENTS}")
    endif()

    add_executable(${ARG_NAME} ${ARG_SOURCES})
    target_link_libraries(${ARG_NAME} PRIVATE ${ARG_LIBS} GTest::gtest_main)
    platform_use_utf8(${ARG_NAME})
    platform_set_warnings(${ARG_NAME})
    platform_enable_sanitizers(${ARG_NAME})
    gtest_discover_tests(${ARG_NAME} DISCOVERY_MODE PRE_TEST)
endfunction()

# Тест test загружает библиотеку library по файлу: путь к ней - в макросе macro. С библиотекой тест
# не компонуется, но собирается она раньше него.
function(platform_test_loads test library macro)
    add_dependencies(${test} ${library})
    target_compile_definitions(${test} PRIVATE "${macro}=\"$<TARGET_FILE:${library}>\"")
endfunction()

# Тест загружает модули с их паспортами. Каталоги - в макросах: PLATFORM_TEST_MODULES - модуль для
# тестов платформы, PLATFORM_MODULES - настоящие модули.
function(platform_test_modules test)
    add_dependencies(${test} platform_module_passports)
    target_compile_definitions(${test} PRIVATE
        "PLATFORM_TEST_MODULES=\"${CMAKE_BINARY_DIR}/test-modules\""
        "PLATFORM_MODULES=\"${CMAKE_LIBRARY_OUTPUT_DIRECTORY}/modules\""
    )
endfunction()
