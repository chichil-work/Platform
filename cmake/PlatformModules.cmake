# Модули (D-058). Модуль регистрирует себя сам: для нового модуля файлы платформы не правятся.
#
# platform_add_module(trade
#     VERSION 2.0.0
#     SHARED_TARGET platform_trade
#     REQUIRES "platform >=0.0.1 <1")
# if(PLATFORM_BUILD_SERVER)
#     ... цель platform_trade_server ...
#     platform_add_server_module(trade platform_trade_server)
# endif()
#
# SHARED_TARGET - общая часть модуля. Клиент получает только её. Серверная часть есть, только когда
# собирается сервер (D-108). Обе цели - SHARED: каждая часть - своя .so или .dll (D-118).
#
# VERSION - версия вида 2.3.0. REQUIRES - по строке на платформу и на каждый модуль, от которого он
# зависит, с допустимыми версиями: >= и <, вместе или по одному. PROVIDES - интерфейсы ядра, которые
# модуль реализует, например platform.print/1 (D-088). Всё это попадает в паспорт модуля.
#
# FOR_TESTS - модуль только для тестов платформы: лежит отдельно, программы его не видят.
#
# Модуль собирается в свой каталог lib/modules/ИМЯ: библиотеки и паспорт module.conf. Сервер
# загружает их оттуда (D-058), клиент пока компонуется с общими частями (D-086).
#
# Наружу из библиотек видны только точки входа, поэтому макросы экспорта классам модуля не нужны.
# Точка входа - один раз в исходниках своей цели, вне пространств имён:
#   PLATFORM_SHARED_MODULE(trade, platform::trade::TradeModule)
#   PLATFORM_SERVER_MODULE(trade, platform::trade::TradeServerModule)
function(platform_add_module name)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "FOR_TESTS" "VERSION;SHARED_TARGET" "REQUIRES;PROVIDES")
    string(LENGTH "${name}" length)
    # Как kernel::isValidModuleName: имя модуля - начало имён его таблиц.
    if(NOT name MATCHES "^[a-z][a-z0-9]*$" OR length GREATER 16 OR name STREQUAL "platform")
        message(FATAL_ERROR "Модуль \"${name}\": имя - до 16 строчных латинских букв и цифр, "
                            "с буквы, не platform")
    endif()
    if(ARG_UNPARSED_ARGUMENTS)
        list(JOIN ARG_UNPARSED_ARGUMENTS " " unknown)
        message(FATAL_ERROR "Модуль ${name}: в platform_add_module лишнее: ${unknown}. "
                            "Серверную часть добавляет platform_add_server_module")
    endif()
    if("${ARG_SHARED_TARGET}" STREQUAL "")
        message(FATAL_ERROR "Модуль ${name}: в platform_add_module не задан SHARED_TARGET")
    endif()
    if(NOT ARG_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        message(FATAL_ERROR "Модуль ${name}: нужна VERSION вида 2.3.0")
    endif()
    set(range "[0-9]+(\\.[0-9]+)?(\\.[0-9]+)?")
    foreach(requirement IN LISTS ARG_REQUIRES)
        if(NOT requirement MATCHES "^[a-z][a-z0-9]*( >=${range})?( <${range})?$")
            message(FATAL_ERROR "Модуль ${name}: в REQUIRES \"${requirement}\", "
                                "а нужно вида \"trade >=2 <3\"")
        endif()
    endforeach()
    if(NOT ARG_REQUIRES MATCHES "(^|;)platform ")
        message(FATAL_ERROR "Модуль ${name}: в REQUIRES нет версии платформы, "
                            "например \"platform >=0.0.1 <1\"")
    endif()
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name} добавлен дважды")
    endif()
    if(ARG_FOR_TESTS)
        set(folder "${CMAKE_BINARY_DIR}/test-modules/${name}")
    else()
        set(folder "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}/modules/${name}")
        set_property(GLOBAL APPEND PROPERTY PLATFORM_CLIENT_MODULE_NAMES "${name}")
    endif()
    platform_check_module_target("${name}" "${ARG_SHARED_TARGET}" "${folder}")
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_NAMES "${name}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_TARGET "${ARG_SHARED_TARGET}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_FOLDER "${folder}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_VERSION "${ARG_VERSION}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_REQUIRES "${ARG_REQUIRES}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_PROVIDES "${ARG_PROVIDES}")
endfunction()

# Цель части модуля - разделяемая библиотека в каталоге модуля, наружу видна только точка входа.
function(platform_check_module_target name target folder)
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "Модуль ${name}: нет цели \"${target}\"")
    endif()
    get_target_property(type "${target}" TYPE)
    if(NOT type STREQUAL "SHARED_LIBRARY")
        message(FATAL_ERROR "Модуль ${name}: цель ${target} должна быть SHARED: "
                            "add_library(${target} SHARED ...)")
    endif()
    platform_hide_symbols("${target}")
    # .dll - RUNTIME, .so - LIBRARY. Библиотека импорта .lib остаётся в lib: модулю она не нужна.
    set_target_properties("${target}" PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${folder}"
        RUNTIME_OUTPUT_DIRECTORY "${folder}"
    )
endfunction()

# Серверная часть модуля. Вызывать после его platform_add_module.
function(platform_add_server_module name target)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(NOT name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name}: сначала platform_add_module, "
                            "потом platform_add_server_module")
    endif()
    get_property(folder GLOBAL PROPERTY PLATFORM_MODULE_${name}_FOLDER)
    platform_check_module_target("${name}" "${target}" "${folder}")
    get_property(added GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET SET)
    if(added)
        message(FATAL_ERROR "Модуль ${name}: серверная часть добавлена дважды")
    endif()
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET "${target}")
endfunction()

# Создаёт паспорта всех модулей (D-088): файл module.conf рядом с библиотеками модуля. Вызывать один
# раз, после всех platform_add_module и platform_add_server_module. Цель platform_module_passports
# собирает модули вместе с паспортами.
function(platform_write_passports)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    foreach(name IN LISTS names)
        get_property(target GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_TARGET)
        get_target_property(dirs "${target}" INTERFACE_INCLUDE_DIRECTORIES)
        if(NOT dirs)
            set(dirs "")
        endif()
        platform_hash_headers(headers_${name} ${dirs})
    endforeach()

    set(script "${PROJECT_SOURCE_DIR}/cmake/WriteModulePassport.cmake")
    set(passports "")
    foreach(name IN LISTS names)
        get_property(target GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_TARGET)
        get_property(serverTarget GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET)
        get_property(folder GLOBAL PROPERTY PLATFORM_MODULE_${name}_FOLDER)
        get_property(version GLOBAL PROPERTY PLATFORM_MODULE_${name}_VERSION)
        get_property(requires GLOBAL PROPERTY PLATFORM_MODULE_${name}_REQUIRES)
        get_property(provides GLOBAL PROPERTY PLATFORM_MODULE_${name}_PROVIDES)
        if(PLATFORM_BUILD_SERVER AND NOT serverTarget)
            message(FATAL_ERROR "Модуль ${name}: нет серверной части, "
                                "добавьте её вызовом platform_add_server_module")
        endif()

        # Заголовки модулей, с которыми он собран: имена и ключи их полей попали в его код.
        set(builtWith "")
        foreach(requirement IN LISTS requires)
            string(REGEX MATCH "^[a-z0-9]+" required "${requirement}")
            if(required IN_LIST names)
                list(APPEND builtWith "${required}:${headers_${required}}")
            endif()
        endforeach()
        list(JOIN requires ", " requires)
        list(JOIN builtWith ", " builtWith)
        list(JOIN provides ", " provides)

        get_property(sharedKey GLOBAL PROPERTY PLATFORM_BUILD_KEY_kernel)
        string(CONCAT text
            "# Паспорт модуля (D-088). Создан при сборке, не править: с ним сверяются до загрузки.\n"
            "format = 1\n"
            "name = ${name}\n"
            "version = ${version}\n"
            "requires = ${requires}\n"
            "headers = ${headers_${name}}\n")
        if(builtWith)
            string(APPEND text "built_with = ${builtWith}\n")
        endif()
        if(provides)
            string(APPEND text "provides = ${provides}\n")
        endif()
        string(APPEND text "shared_key = ${sharedKey}\n")
        set(serverArgument "")
        if(serverTarget)
            get_property(serverKey GLOBAL PROPERTY PLATFORM_BUILD_KEY_storage)
            string(APPEND text "server_key = ${serverKey}\n")
            set(serverArgument "-DSERVER=$<TARGET_FILE:${serverTarget}>")
        endif()
        set(template "${CMAKE_CURRENT_BINARY_DIR}/passports/${name}.conf")
        file(CONFIGURE OUTPUT "${template}" CONTENT "${text}" @ONLY)

        set(passport "${folder}/module.conf")
        add_custom_command(
            OUTPUT "${passport}"
            COMMAND "${CMAKE_COMMAND}"
                "-DTEMPLATE=${template}"
                "-DOUTPUT=${passport}"
                "-DSHARED=$<TARGET_FILE:${target}>"
                ${serverArgument}
                -P "${script}"
            DEPENDS "${target}" ${serverTarget} "${template}" "${script}"
            COMMENT "Writing passport of module ${name}"
            VERBATIM
        )
        list(APPEND passports "${passport}")
    endforeach()
    add_custom_target(platform_module_passports ALL DEPENDS ${passports})
endfunction()

# Линкует target с общими частями всех модулей и создаёт clientModules() с их точками входа. Под
# Windows ещё и кладёт .dll рядом с программой. Вызывать после всех platform_add_module.
function(platform_link_client_modules target)
    get_property(names GLOBAL PROPERTY PLATFORM_CLIENT_MODULE_NAMES)
    set(targets "")
    set(declarations "")
    set(calls "")
    foreach(name IN LISTS names)
        get_property(sharedTarget GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_TARGET)
        list(APPEND targets "${sharedTarget}")
        string(APPEND declarations
            "extern \"C\" const platform::kernel::Module* platform_shared_module_${name}();\n")
        string(APPEND calls "        platform_shared_module_${name}(),\n")
    endforeach()

    set(output "${CMAKE_CURRENT_BINARY_DIR}/generated/ClientModules.cpp")
    file(CONFIGURE OUTPUT "${output}" CONTENT [=[
// Создан CMake по вызовам platform_add_module (D-086). Не править.
#include "ClientModules.hpp"

@declarations@
namespace platform::client {

std::vector<const kernel::Module*> clientModules() {
    return {
@calls@    };
}

} // namespace platform::client
]=] @ONLY)
    target_sources(${target} PRIVATE "${output}")
    target_link_libraries(${target} PRIVATE ${targets})
    if(WIN32)
        foreach(moduleTarget IN LISTS targets)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "$<TARGET_FILE:${moduleTarget}>" "$<TARGET_FILE_DIR:${target}>"
                VERBATIM
            )
        endforeach()
    endif()
endfunction()
