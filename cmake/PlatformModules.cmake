# Модули сервера (D-058). Модуль регистрирует себя сам, сервер получает их список через
# platform_link_modules: для нового модуля файлы платформы не правятся.
#
# platform_add_module(trade SERVER_TARGET platform_trade_server)
#
# В исходниках SERVER_TARGET один раз, вне пространств имён:
#   PLATFORM_SERVER_MODULE(trade, platform::trade::TradeServerModule)
function(platform_add_module name)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "SERVER_TARGET" "")
    string(LENGTH "${name}" length)
    # Как kernel::isValidModuleName: имя модуля - начало имён его таблиц.
    if(NOT name MATCHES "^[a-z][a-z0-9]*$" OR length GREATER 16 OR name STREQUAL "platform")
        message(FATAL_ERROR "Модуль \"${name}\": имя - до 16 строчных латинских букв и цифр, "
                            "с буквы, не platform")
    endif()
    if(NOT TARGET "${ARG_SERVER_TARGET}")
        message(FATAL_ERROR "Модуль ${name}: нет цели SERVER_TARGET \"${ARG_SERVER_TARGET}\"")
    endif()
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name} добавлен дважды")
    endif()
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_NAMES "${name}")
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_TARGETS "${ARG_SERVER_TARGET}")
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
