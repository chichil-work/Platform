# Тест пакета платформы: создаёт его, распаковывает и собирает с ним пример модуля, как это сделал
# бы прикладной разработчик. Потом спрашивает сервер из пакета, годен ли модуль, и собирает из
# архивов поставку с ним (D-139).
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
# Загрузчик копируют на компьютер пользователя без остального пакета.
file(GLOB loader "${platform}/bin/platform" "${platform}/bin/platform.exe")
file(COPY ${loader} DESTINATION "${work}/loader")
file(GLOB loader "${work}/loader/*")
run("${loader}")
if(EXISTS "${platform}/bin/platform_server")
    # Пустой файл: настройки этого компьютера тесту не нужны.
    file(WRITE "${work}/server.conf" "")
    run("${platform}/bin/platform_server" --config "${work}/server.conf" check-modules)
    if(NOT output MATCHES "example 1\\.0\\.0: годен")
        message(FATAL_ERROR "Сервер из пакета не принял модуль:\n${output}")
    endif()
endif()

# Архив модуля.
set(scripts "${platform}/lib/cmake/Platform")
run("${CMAKE_COMMAND}" --install "${work}/build" --prefix "${work}/installed")
run("${CMAKE_COMMAND}" "-DINSTALLED=${work}/installed" -DSYSTEM=test "-DOUTPUT=${work}/archives"
    -P "${scripts}/PackModules.cmake")
set(module "${work}/archives/example-1.0.0-test.tar.gz")
if(NOT EXISTS "${platform}/bin/platform_server")
    if(NOT EXISTS "${module}")
        message(FATAL_ERROR "Нет архива ${module}")
    endif()
    return()
endif()

set(delivery "${work}/delivery")
foreach(archive IN ITEMS "${archives}" "${module}")
    run("${CMAKE_COMMAND}" "-DSERVER=${archive}" "-DLINUX_CLIENT=${archive}"
        "-DOUTPUT=${work}/archives" -P "${scripts}/BuildDelivery.cmake")
endforeach()
file(ARCHIVE_EXTRACT INPUT "${work}/archives/${PACKAGE_NAME}-delivery.tar.gz" DESTINATION "${work}")
file(RENAME "${work}/${PACKAGE_NAME}-delivery" "${delivery}")
set(check "${delivery}/bin/platform_server" --config "${work}/server.conf" check-delivery)
run(${check})
if(NOT output MATCHES "файлы целы\nКлиент linux-x86_64 .*: файлов: 3,")
    message(FATAL_ERROR "Поставка не та:\n${output}")
endif()
string(REGEX MATCH "Версия [^,]+" empty "${output}")
if(NOT EXISTS "${delivery}/loaders/linux-x86_64/platform")
    message(FATAL_ERROR "В поставке нет загрузчика")
endif()

# Модуль распаковывают поверх поставки, без верхнего каталога архива.
file(ARCHIVE_EXTRACT INPUT "${work}/archives/example-1.0.0-test-delivery.tar.gz"
    DESTINATION "${work}")
file(COPY "${work}/example-1.0.0-test-delivery/" DESTINATION "${delivery}")
run(${check})
string(REGEX MATCH "Версия [^,]+" filled "${output}")
if(NOT output MATCHES "файлов: 5," OR filled STREQUAL empty)
    message(FATAL_ERROR "Модуль не попал в поставку:\n${output}")
endif()

file(APPEND "${delivery}/clients/linux-x86_64/bin/platform_client" "лишнее")
execute_process(COMMAND ${check} RESULT_VARIABLE result OUTPUT_VARIABLE output)
if(result EQUAL 0 OR NOT output MATCHES "clients/linux-x86_64/bin/platform_client испорчен")
    message(FATAL_ERROR "Испорченный файл не замечен:\n${output}")
endif()
