# Тест пакета платформы: создаёт его, распаковывает и собирает с ним пример модуля, как это сделал
# бы прикладной разработчик. Потом спрашивает сервер из пакета, годен ли модуль.
#   cmake -DBUILD_DIR=... -DPACKAGE_NAME=... -DCPACK=... -DGENERATOR=... -DCOMPILER=...
#         -DBUILD_TYPE=... -P CheckPackage.cmake
cmake_minimum_required(VERSION 3.22)

function(run)
    execute_process(COMMAND ${ARGN}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        list(JOIN ARGN " " command)
        message(FATAL_ERROR "${command}\nкод ${result}\n${output}")
    endif()
    set(output "${output}" PARENT_SCOPE)
endfunction()

# Прежние пакеты публиковать нельзя, а имя у них могло быть другим.
file(REMOVE_RECURSE "${BUILD_DIR}/package" "${BUILD_DIR}/package-check")
run("${CPACK}" --config "${BUILD_DIR}/CPackConfig.cmake")
file(GLOB archives "${BUILD_DIR}/package/${PACKAGE_NAME}.*")
list(LENGTH archives count)
if(NOT count EQUAL 1)
    message(FATAL_ERROR "Нужен один пакет ${PACKAGE_NAME}, а есть: ${archives}")
endif()

set(work "${BUILD_DIR}/package-check")
file(ARCHIVE_EXTRACT INPUT "${archives}" DESTINATION "${work}")
set(platform "${work}/${PACKAGE_NAME}")
# Исходникам платформы в пакете не место.
file(GLOB_RECURSE sources RELATIVE "${platform}" "${platform}/*.cpp")
list(FILTER sources EXCLUDE REGEX "^example/")
if(sources)
    message(FATAL_ERROR "В пакете исходники: ${sources}")
endif()

file(COPY "${platform}/example" DESTINATION "${work}")
# Первая настройка - без пути к пакету, как бывает по ошибке: она не должна испортить следующую.
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${work}/example" -B "${work}/build" -G "${GENERATOR}"
    "-DCMAKE_CXX_COMPILER=${COMPILER}" "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}"
    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
if(result EQUAL 0)
    # На этом компьютере нашлась другая платформа, проверять нечего.
    file(REMOVE_RECURSE "${work}/build")
endif()
run("${CMAKE_COMMAND}" -S "${work}/example" -B "${work}/build" -G "${GENERATOR}"
    "-DCMAKE_PREFIX_PATH=${platform}"
    "-DCMAKE_CXX_COMPILER=${COMPILER}"
    "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}"
    -DPLATFORM_WARNINGS_AS_ERRORS=ON)
run("${CMAKE_COMMAND}" --build "${work}/build" --parallel 2)
run("${CMAKE_COMMAND}" --install "${work}/build")
foreach(file lib/modules/example/module.conf
        include/modules/example/platform/example/records/Note.hpp)
    if(NOT EXISTS "${platform}/${file}")
        message(FATAL_ERROR "Модуль не установлен: нет ${platform}/${file}")
    endif()
endforeach()

run("${platform}/bin/platform_client")
if(EXISTS "${platform}/bin/platform_server")
    # Пустой файл: настройки этого компьютера тесту не нужны.
    file(WRITE "${work}/server.conf" "")
    run("${platform}/bin/platform_server" --config "${work}/server.conf" check-modules)
    if(NOT output MATCHES "example 1\\.0\\.0: годен")
        message(FATAL_ERROR "Сервер из пакета не принял модуль:\n${output}")
    endif()
endif()
