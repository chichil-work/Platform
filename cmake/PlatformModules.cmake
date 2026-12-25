# Модули (D-058). Модуль регистрирует себя сам, сервер получает их список через
# platform_link_modules, а клиент - через platform_link_client_modules (D-086): для нового модуля
# файлы платформы не правятся.
#
# platform_add_module(trade
#     SHARED_TARGET platform_trade
#     SHARED_CLASS platform::trade::TradeModule
#     SHARED_HEADER platform/trade/TradeModule.hpp)
# if(PLATFORM_BUILD_SERVER)
#     ... цель platform_trade_server ...
#     platform_add_server_module(trade platform_trade_server)
# endif()
#
# SHARED_* - общая часть модуля: её цель, класс kernel::Module и заголовок с ним. Клиент получает
# только её. Серверная часть есть, только когда собирается сервер (D-108).
#
# В исходниках серверной цели один раз, вне пространств имён:
#   PLATFORM_SERVER_MODULE(trade, platform::trade::TradeServerModule)
function(platform_add_module name)
    set(parameters SHARED_TARGET SHARED_CLASS SHARED_HEADER)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "${parameters}" "")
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
    foreach(parameter IN LISTS parameters)
        if("${ARG_${parameter}}" STREQUAL "")
            message(FATAL_ERROR "Модуль ${name}: в platform_add_module не задан ${parameter}")
        endif()
    endforeach()
    if(NOT TARGET "${ARG_SHARED_TARGET}")
        message(FATAL_ERROR "Модуль ${name}: нет цели SHARED_TARGET \"${ARG_SHARED_TARGET}\"")
    endif()
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name} добавлен дважды")
    endif()
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_NAMES "${name}")
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_SHARED_TARGETS "${ARG_SHARED_TARGET}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_CLASS "${ARG_SHARED_CLASS}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_HEADER "${ARG_SHARED_HEADER}")
endfunction()

# Серверная часть модуля. Вызывать после его platform_add_module.
function(platform_add_server_module name target)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(NOT name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name}: сначала platform_add_module, "
                            "потом platform_add_server_module")
    endif()
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "Модуль ${name}: нет цели серверной части \"${target}\"")
    endif()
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

# Линкует target с общими частями всех модулей и создаёт clientModules() с их списком.
# Вызывать после всех platform_add_module.
function(platform_link_client_modules target)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    get_property(targets GLOBAL PROPERTY PLATFORM_MODULE_SHARED_TARGETS)
    set(includes "")
    set(instances "")
    set(pointers "")
    foreach(name IN LISTS names)
        get_property(class GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_CLASS)
        get_property(header GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_HEADER)
        string(APPEND includes "#include <${header}>\n")
        string(APPEND instances "    static const ${class} module_${name}{};\n")
        string(APPEND pointers "        &module_${name},\n")
    endforeach()

    set(output "${CMAKE_CURRENT_BINARY_DIR}/generated/ClientModules.cpp")
    file(CONFIGURE OUTPUT "${output}" CONTENT [=[
// Создан CMake по вызовам platform_add_module (D-086). Не править.
#include "ClientModules.hpp"
@includes@
namespace platform::client {

std::vector<const kernel::Module*> clientModules() {
@instances@    return {
@pointers@    };
}

} // namespace platform::client
]=] @ONLY)
    target_sources(${target} PRIVATE "${output}")
    target_link_libraries(${target} PRIVATE ${targets})
endfunction()
