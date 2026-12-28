# Архивы модулей для разработчиков (D-139): библиотеки, паспорт и открытые заголовки одного модуля.
# С ними собирают модули, которые от него зависят, из них же составляют поставку - см.
# BuildDelivery.cmake. Сначала модули ставятся в пустой каталог:
#   cmake --install build --prefix КАТАЛОГ
#   cmake -DINSTALLED=КАТАЛОГ -DSYSTEM=ubuntu-24.04 -DOUTPUT=АРХИВЫ [-DLABEL=dev] -P PackModules.cmake
# Получится АРХИВЫ/trade-2.0.0-ubuntu-24.04.tar.gz, для Windows - .zip. LABEL - вместо версии в имени.
cmake_minimum_required(VERSION 3.22)

foreach(name IN ITEMS INSTALLED SYSTEM OUTPUT)
    if("${${name}}" STREQUAL "")
        message(FATAL_ERROR "Не задан параметр ${name}")
    endif()
    if(NOT name STREQUAL "SYSTEM")
        get_filename_component(${name} "${${name}}" ABSOLUTE)
    endif()
endforeach()

file(GLOB passports "${INSTALLED}/lib/modules/*/module.conf")
if(NOT passports)
    message(FATAL_ERROR "В ${INSTALLED}/lib/modules нет модулей")
endif()
set(work "${OUTPUT}/work")
foreach(passport IN LISTS passports)
    get_filename_component(folder "${passport}" DIRECTORY)
    get_filename_component(module "${folder}" NAME)
    file(STRINGS "${passport}" version REGEX "^version = ")
    string(REPLACE "version = " "" version "${version}")
    if(LABEL)
        set(version "${LABEL}")
    endif()
    set(archive "${module}-${version}-${SYSTEM}")
    file(REMOVE_RECURSE "${work}")
    file(COPY "${folder}" DESTINATION "${work}/${archive}/lib/modules")
    file(COPY "${INSTALLED}/include/modules/${module}" DESTINATION "${work}/${archive}/include/modules")
    if(SYSTEM MATCHES "^windows")
        set(file "${OUTPUT}/${archive}.zip")
        set(options cf "${file}" --format=zip)
    else()
        set(file "${OUTPUT}/${archive}.tar.gz")
        set(options czf "${file}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar ${options} "${archive}"
        WORKING_DIRECTORY "${work}" COMMAND_ERROR_IS_FATAL ANY)
    message(STATUS "${file}")
endforeach()
file(REMOVE_RECURSE "${work}")
