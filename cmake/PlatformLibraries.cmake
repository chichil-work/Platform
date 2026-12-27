# Разделяемые библиотеки: kernel, storage и обе части модулей (D-118).

if(WIN32)
    set(PLATFORM_EXPORT_ATTRIBUTE "__declspec(dllexport)")
    set(PLATFORM_IMPORT_ATTRIBUTE "__declspec(dllimport)")
else()
    set(PLATFORM_EXPORT_ATTRIBUTE "__attribute__((visibility(\"default\")))")
    set(PLATFORM_IMPORT_ATTRIBUTE "${PLATFORM_EXPORT_ATTRIBUTE}")
endif()

# Наружу видно только помеченное макросом экспорта. Под Windows так всегда, на Linux это включается
# здесь: забытый макрос - ошибка сборки на обеих ОС, а не только под Windows.
function(platform_hide_symbols target)
    set_target_properties(${target} PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    get_target_property(type ${target} TYPE)
    if(NOT WIN32 AND type STREQUAL "SHARED_LIBRARY")
        # Чего не хватает библиотеке, видно при её сборке, а не при загрузке.
        target_link_options(${target} PRIVATE LINKER:-z,defs)
    endif()
endfunction()

# Создаёт <platform/name/Export.hpp> с макросом PLATFORM_<NAME>_EXPORT для открытых заголовков
# библиотеки. target - цель, которая компилирует её исходники. MODULE_EXPORT добавляет
# PLATFORM_MODULE_EXPORT - для точек входа модулей: их модуль всегда отдаёт, а не берёт.
#
# Не GenerateExportHeader: его заголовок зависит от версии CMake, а открытые заголовки войдут в ключ
# сборки модулей (D-118).
function(platform_export_header target name)
    cmake_parse_arguments(PARSE_ARGV 2 ARG "MODULE_EXPORT" "" "")
    string(TOUPPER "PLATFORM_${name}" prefix)
    set(moduleExport "")
    if(ARG_MODULE_EXPORT)
        set(moduleExport "\n#define PLATFORM_MODULE_EXPORT ${PLATFORM_EXPORT_ATTRIBUTE}\n")
    endif()
    set(root "${CMAKE_CURRENT_BINARY_DIR}/generated")
    file(CONFIGURE OUTPUT "${root}/platform/${name}/Export.hpp" CONTENT [=[
// Создан CMake (cmake/PlatformLibraries.cmake). Не править.
#pragma once

#ifdef @prefix@_BUILDING
#define @prefix@_EXPORT @PLATFORM_EXPORT_ATTRIBUTE@
#else
#define @prefix@_EXPORT @PLATFORM_IMPORT_ATTRIBUTE@
#endif
@moduleExport@]=] @ONLY)
    target_compile_definitions(${target} PRIVATE ${prefix}_BUILDING)
    target_include_directories(${target} PUBLIC "$<BUILD_INTERFACE:${root}>")
endfunction()
