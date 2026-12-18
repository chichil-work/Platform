# Record модуля находятся сами (D-056). Каждый Record - пара файлов с одним именем:
# SOURCE_DIR/<Имя>.cpp и INCLUDE_DIR/<HEADER_DIR>/<Имя>.hpp, в них struct <Имя> со
# static describe(). Функция добавляет их в цель и создаёт <MODULE_CLASS>::records() со всеми
# Record по алфавиту. Новый Record - два файла, больше ничего; удалённый файл убирает Record.
#
# platform_add_records(platform_trade
#     MODULE_CLASS TradeModule
#     MODULE_HEADER platform/trade/TradeModule.hpp
#     NAMESPACE platform::trade
#     SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shared/src/records"
#     INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shared/include"
#     HEADER_DIR platform/trade/records)
function(platform_add_records target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG ""
        "MODULE_CLASS;MODULE_HEADER;NAMESPACE;SOURCE_DIR;INCLUDE_DIR;HEADER_DIR" "")

    # CONFIGURE_DEPENDS: новый или удалённый файл замечает и обычная пересборка.
    file(GLOB sources CONFIGURE_DEPENDS "${ARG_SOURCE_DIR}/*.cpp")
    list(SORT sources)
    if(NOT sources)
        message(FATAL_ERROR "${ARG_MODULE_CLASS}: в ${ARG_SOURCE_DIR} нет ни одного Record")
    endif()

    set(includes "")
    set(calls "")
    foreach(source IN LISTS sources)
        get_filename_component(name "${source}" NAME_WE)
        set(header "${ARG_INCLUDE_DIR}/${ARG_HEADER_DIR}/${name}.hpp")
        if(NOT EXISTS "${header}")
            message(FATAL_ERROR "Record ${name}: есть ${source}, но нет ${header}")
        endif()
        target_sources(${target} PRIVATE "${source}" "${header}")
        string(APPEND includes "#include <${ARG_HEADER_DIR}/${name}.hpp>\n")
        string(APPEND calls "        ${name}::describe(),\n")
    endforeach()

    # file(CONFIGURE) переписывает файл, только если он изменился: лишней пересборки нет.
    set(output "${CMAKE_CURRENT_BINARY_DIR}/generated/${ARG_MODULE_CLASS}Records.cpp")
    file(CONFIGURE OUTPUT "${output}" CONTENT [=[
// Создан CMake по файлам @ARG_SOURCE_DIR@ (D-056). Не править: новый Record - два файла там.
#include <@ARG_MODULE_HEADER@>
@includes@
#include <vector>

namespace @ARG_NAMESPACE@ {

std::vector<kernel::RecordDescriptor> @ARG_MODULE_CLASS@::records() const {
    return {
@calls@    };
}

} // namespace @ARG_NAMESPACE@
]=] @ONLY)
    target_sources(${target} PRIVATE "${output}")
endfunction()
