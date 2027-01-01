# Ключ сборки (D-088, D-118): то, от чего зависит, подойдут ли друг другу платформа и модуль. Через
# их границу идут типы C++, поэтому ключи сравниваются точно. Ключ - пары "имя:значение" через
# пробел: по нему видно, что именно не совпало.

# Записывает в output хеш заголовков из каталогов ARGN. Правка заголовка запускает конфигурацию
# заново, и хеш всегда соответствует исходникам.
function(platform_hash_headers output)
    set(lines "")
    foreach(dir IN LISTS ARGN)
        file(GLOB_RECURSE headers RELATIVE "${dir}" CONFIGURE_DEPENDS "${dir}/*.hpp")
        # Сам ключ в свой хеш не входит.
        list(FILTER headers EXCLUDE REGEX "/BuildKey\\.hpp$")
        foreach(header IN LISTS headers)
            file(SHA256 "${dir}/${header}" hash)
            list(APPEND lines "${header} ${hash}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${dir}/${header}")
        endforeach()
    endforeach()
    list(SORT lines)
    string(SHA256 hash "${lines}")
    string(SUBSTRING "${hash}" 0 16 hash)
    set(${output} "${hash}" PARENT_SCOPE)
endfunction()

# Компилятор, стандартная библиотека, архитектура, санитайзеры, под Windows ещё и её вариант.
function(platform_toolchain_key output)
    string(TOLOWER "${CMAKE_CXX_COMPILER_ID}" compiler)
    string(REGEX MATCH "^[0-9]+" major "${CMAKE_CXX_COMPILER_VERSION}")
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" arch)
    if(WIN32)
        set(stdlib msvc)
    else()
        include(CheckCXXSymbolExists)
        check_cxx_symbol_exists(_LIBCPP_VERSION version PLATFORM_USES_LIBCXX)
        if(PLATFORM_USES_LIBCXX)
            set(stdlib libc++)
        else()
            set(stdlib libstdc++)
        endif()
    endif()
    set(sanitizers none)
    if(PLATFORM_ENABLE_SANITIZERS)
        set(sanitizers address,undefined)
    elseif(PLATFORM_ENABLE_THREAD_SANITIZER)
        set(sanitizers thread)
    endif()
    set(key "compiler:${compiler}-${major} stdlib:${stdlib} arch:${arch} sanitizers:${sanitizers}")
    if(WIN32)
        # Контейнеры std в Debug и Release устроены по-разному.
        if(CMAKE_BUILD_TYPE STREQUAL "Debug")
            string(APPEND key " runtime:debug")
        else()
            string(APPEND key " runtime:release")
        endif()
    endif()
    set(${output} "${key}" PARENT_SCOPE)
endfunction()

# Создаёт <platform/name/BuildKey.hpp> с макросом PLATFORM_<NAME>_BUILD_KEY и запоминает ключ для
# паспортов. target - цель с открытыми заголовками библиотеки в каталоге include и созданными
# platform_export_header, поэтому вызывать после неё. BASE - библиотека, чей ключ входит в этот,
# EXTRA - ещё пары "имя:значение" в конец ключа.
function(platform_build_key target name)
    cmake_parse_arguments(PARSE_ARGV 2 ARG "" "BASE;EXTRA" "")
    set(root "${CMAKE_CURRENT_BINARY_DIR}/generated")
    platform_hash_headers(hash "${CMAKE_CURRENT_SOURCE_DIR}/include" "${root}")
    if(ARG_BASE)
        get_property(rest GLOBAL PROPERTY PLATFORM_BUILD_KEY_${ARG_BASE})
    else()
        platform_toolchain_key(rest)
    endif()
    set(key "${name}:${hash} ${rest}")
    if(ARG_EXTRA)
        string(APPEND key " ${ARG_EXTRA}")
    endif()
    set_property(GLOBAL PROPERTY PLATFORM_BUILD_KEY_${name} "${key}")

    string(TOUPPER "PLATFORM_${name}_BUILD_KEY" macro)
    file(CONFIGURE OUTPUT "${root}/platform/${name}/BuildKey.hpp" CONTENT [=[
// Создан CMake (cmake/PlatformBuildKey.cmake). Не править.
#pragma once

#define @macro@ "@key@"
]=] @ONLY)
endfunction()
