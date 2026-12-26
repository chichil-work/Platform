# Модули (D-058). Модуль регистрирует себя сам, сервер получает их список через
# platform_link_modules, а клиент - через platform_link_client_modules (D-086): для нового модуля
# файлы платформы не правятся.
#
# platform_add_module(trade
#     SHARED_TARGET platform_trade)
# if(PLATFORM_BUILD_SERVER)
#     ... цель platform_trade_server ...
#     platform_add_server_module(trade platform_trade_server)
# endif()
#
# SHARED_TARGET - общая часть модуля. Клиент получает только её. Серверная часть есть, только когда
# собирается сервер (D-108). Обе цели - SHARED: каждая часть - своя .so или .dll (D-118).
#
# Наружу из них видны только точки входа, поэтому макросы экспорта классам модуля не нужны. Точка
# входа - один раз в исходниках своей цели, вне пространств имён:
#   PLATFORM_SHARED_MODULE(trade, platform::trade::TradeModule)
#   PLATFORM_SERVER_MODULE(trade, platform::trade::TradeServerModule)
function(platform_add_module name)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "SHARED_TARGET" "")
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
    platform_check_module_target("${name}" "${ARG_SHARED_TARGET}")
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name} добавлен дважды")
    endif()
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_NAMES "${name}")
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_SHARED_TARGETS "${ARG_SHARED_TARGET}")
endfunction()

# Цель части модуля - разделяемая библиотека, наружу видна только точка входа.
function(platform_check_module_target name target)
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "Модуль ${name}: нет цели \"${target}\"")
    endif()
    get_target_property(type "${target}" TYPE)
    if(NOT type STREQUAL "SHARED_LIBRARY")
        message(FATAL_ERROR "Модуль ${name}: цель ${target} должна быть SHARED: "
                            "add_library(${target} SHARED ...)")
    endif()
    platform_hide_symbols("${target}")
endfunction()

# Серверная часть модуля. Вызывать после его platform_add_module.
function(platform_add_server_module name target)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(NOT name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name}: сначала platform_add_module, "
                            "потом platform_add_server_module")
    endif()
    platform_check_module_target("${name}" "${target}")
    get_property(added GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET SET)
    if(added)
        message(FATAL_ERROR "Модуль ${name}: серверная часть добавлена дважды")
    endif()
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET "${target}")
endfunction()

# Линкует target с серверными частями всех модулей и создаёт moduleEntries() с их точками входа.
# Вызывать после всех platform_add_module.
function(platform_link_modules target)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    set(targets "")
    set(declarations "")
    set(calls "")
    foreach(name IN LISTS names)
        get_property(serverTarget GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET)
        if(NOT serverTarget)
            message(FATAL_ERROR "Модуль ${name}: нет серверной части, "
                                "добавьте её вызовом platform_add_server_module")
        endif()
        list(APPEND targets "${serverTarget}")
        string(APPEND declarations
            "extern \"C\" const platform::storage::ModuleEntry* platform_module_entry_${name}();\n")
        string(APPEND calls "        platform_module_entry_${name}(),\n")
    endforeach()

    set(output "${CMAKE_CURRENT_BINARY_DIR}/generated/ModuleEntries.cpp")
    file(CONFIGURE OUTPUT "${output}" CONTENT [=[
// Создан CMake по вызовам platform_add_module (D-058). Не править.
#include "ModuleEntries.hpp"

@declarations@
namespace platform::server {

std::vector<const storage::ModuleEntry*> moduleEntries() {
    return {
@calls@    };
}

} // namespace platform::server
]=] @ONLY)
    target_sources(${target} PRIVATE "${output}")
    target_link_libraries(${target} PRIVATE ${targets})
endfunction()

# Линкует target с общими частями всех модулей и создаёт clientModules() с их точками входа.
# Вызывать после всех platform_add_module.
function(platform_link_client_modules target)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    get_property(targets GLOBAL PROPERTY PLATFORM_MODULE_SHARED_TARGETS)
    set(declarations "")
    set(calls "")
    foreach(name IN LISTS names)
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
endfunction()
