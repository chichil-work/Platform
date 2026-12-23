# Модули (D-058). Модуль регистрирует себя сам, сервер получает их список через
# platform_link_modules, а клиент - через platform_link_client_modules (D-086): для нового модуля
# файлы платформы не правятся.
#
# platform_add_module(trade
#     SERVER_TARGET platform_trade_server
#     SHARED_TARGET platform_trade
#     SHARED_CLASS platform::trade::TradeModule
#     SHARED_HEADER platform/trade/TradeModule.hpp)
#
# SHARED_* - общая часть модуля: её цель, класс kernel::Module и заголовок с ним. Клиент получает
# только её.
#
# В исходниках SERVER_TARGET один раз, вне пространств имён:
#   PLATFORM_SERVER_MODULE(trade, platform::trade::TradeServerModule)
function(platform_add_module name)
    set(parameters SERVER_TARGET SHARED_TARGET SHARED_CLASS SHARED_HEADER)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "${parameters}" "")
    string(LENGTH "${name}" length)
    # Как kernel::isValidModuleName: имя модуля - начало имён его таблиц.
    if(NOT name MATCHES "^[a-z][a-z0-9]*$" OR length GREATER 16 OR name STREQUAL "platform")
        message(FATAL_ERROR "Модуль \"${name}\": имя - до 16 строчных латинских букв и цифр, "
                            "с буквы, не platform")
    endif()
    foreach(parameter IN LISTS parameters)
        if("${ARG_${parameter}}" STREQUAL "")
            message(FATAL_ERROR "Модуль ${name}: в platform_add_module не задан ${parameter}")
        endif()
    endforeach()
    foreach(parameter IN ITEMS SERVER_TARGET SHARED_TARGET)
        if(NOT TARGET "${ARG_${parameter}}")
            message(FATAL_ERROR "Модуль ${name}: нет цели ${parameter} \"${ARG_${parameter}}\"")
        endif()
    endforeach()
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name} добавлен дважды")
    endif()
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_NAMES "${name}")
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_TARGETS "${ARG_SERVER_TARGET}")
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_SHARED_TARGETS "${ARG_SHARED_TARGET}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_CLASS "${ARG_SHARED_CLASS}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_HEADER "${ARG_SHARED_HEADER}")
endfunction()

# Линкует target со всеми добавленными модулями и создаёт moduleEntries() с их точками входа.
# Вызывать после всех platform_add_module.
function(platform_link_modules target)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    get_property(targets GLOBAL PROPERTY PLATFORM_MODULE_TARGETS)
    set(declarations "")
    set(calls "")
    foreach(name IN LISTS names)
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
