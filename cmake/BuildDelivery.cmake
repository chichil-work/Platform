# Собирает архив поставки (D-139) из архивов, которые выпустил CI: одной платформы или одного модуля.
#   cmake -DSERVER=АРХИВ -DLINUX_CLIENT=АРХИВ -DWINDOWS_CLIENT=АРХИВ -DOUTPUT=КАТАЛОГ
#         -P BuildDelivery.cmake
# SERVER - для той Ubuntu, на которой работает сервер. LINUX_CLIENT - для 24.04: такой клиент
# запускается и на 26.04. WINDOWS_CLIENT - windows-release. Клиента можно не задавать, но хотя бы
# один нужен. Получится КАТАЛОГ/ИМЯ_АРХИВА_СЕРВЕРА-delivery.tar.gz:
#   платформа - bin и lib сервера, clients/linux-x86_64, clients/windows-x86_64, загрузчики клиента в
#     loaders и SHA256SUMS;
#   модуль - то, что распаковывают поверх: lib/modules/ИМЯ и clients/*/lib/modules/ИМЯ.
cmake_minimum_required(VERSION 3.22)

if(NOT SERVER OR NOT OUTPUT OR NOT (LINUX_CLIENT OR WINDOWS_CLIENT))
    message(FATAL_ERROR "Нужны SERVER, OUTPUT и хотя бы один из LINUX_CLIENT и WINDOWS_CLIENT")
endif()
get_filename_component(OUTPUT "${OUTPUT}" ABSOLUTE)
set(work "${OUTPUT}/work")
file(REMOVE_RECURSE "${work}")

# Распаковывает архив. В result - единственный каталог, который в нём лежит.
function(extract archive name result)
    get_filename_component(archive "${archive}" ABSOLUTE)
    if(NOT EXISTS "${archive}")
        message(FATAL_ERROR "Нет архива ${archive}")
    endif()
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${work}/${name}")
    file(GLOB found LIST_DIRECTORIES true "${work}/${name}/*")
    list(LENGTH found count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "В архиве ${archive} должен быть один каталог")
    endif()
    set(${result} "${found}" PARENT_SCOPE)
endfunction()

# Значение строки "ключ = значение".
function(read_value file key result)
    file(STRINGS "${file}" line REGEX "^${key} = ")
    string(REGEX REPLACE "^${key} = " "" line "${line}")
    set(${result} "${line}" PARENT_SCOPE)
endfunction()

function(copy_files destination)
    file(GLOB files ${ARGN})
    file(COPY ${files} DESTINATION "${destination}")
endfunction()

# Архивы собраны из одного и того же.
function(require_same file other)
    foreach(key IN ITEMS name version commit)
        read_value("${file}" "${key}" expected)
        read_value("${other}" "${key}" actual)
        if(NOT expected STREQUAL actual)
            message(FATAL_ERROR "Архивы разные: ${key} - \"${expected}\" и \"${actual}\"")
        endif()
    endforeach()
endfunction()

extract("${SERVER}" server server)
get_filename_component(name "${server}" NAME)
set(name "${name}-delivery")
set(delivery "${work}/${name}")
if(EXISTS "${server}/platform.txt")
    set(module "")
    set(description platform.txt)
    copy_files("${delivery}/bin" "${server}/bin/platform_server*")
    copy_files("${delivery}/lib" "${server}/lib/*.so*")
    file(COPY "${server}/platform.txt" DESTINATION "${delivery}")
    file(COPY_FILE "${server}/lib/cmake/Platform/DeliveryReadme.md" "${delivery}/README.md")
    # Каталоги модулей пусты: их добавляют из других архивов.
    file(MAKE_DIRECTORY "${delivery}/lib/modules")
else()
    file(GLOB passports "${server}/lib/modules/*/module.conf")
    list(LENGTH passports count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "В архиве ${SERVER} нет ни платформы, ни одного модуля")
    endif()
    get_filename_component(module "${passports}" DIRECTORY)
    get_filename_component(module "${module}" NAME)
    set(description "lib/modules/${module}/module.conf")
    file(COPY "${server}/lib/modules/${module}" DESTINATION "${delivery}/lib/modules")
endif()

foreach(system IN ITEMS LINUX WINDOWS)
    if(NOT ${system}_CLIENT)
        continue()
    endif()
    extract("${${system}_CLIENT}" "${system}" client)
    if(NOT EXISTS "${client}/${description}")
        message(FATAL_ERROR "В архиве ${${system}_CLIENT} нет ${description}")
    endif()
    require_same("${server}/${description}" "${client}/${description}")
    string(TOLOWER "${system}-x86_64" target)
    set(folder "${delivery}/clients/${target}")
    if(module)
        # Серверной части у клиента быть не должно.
        read_value("${client}/${description}" shared_library library)
        file(COPY "${client}/${description}" "${client}/lib/modules/${module}/${library}"
            DESTINATION "${folder}/lib/modules/${module}")
        continue()
    endif()
    copy_files("${folder}/bin" "${client}/bin/platform_client*" "${client}/bin/*.dll")
    file(COPY "${client}/platform.txt" DESTINATION "${folder}")
    if(system STREQUAL "WINDOWS")
        file(COPY "${client}/licenses" DESTINATION "${folder}")
    else()
        copy_files("${folder}/lib" "${client}/lib/libplatform_kernel.so*")
    endif()
    file(MAKE_DIRECTORY "${folder}/lib/modules")
    # Загрузчику из библиотек нужны только чужие, под Windows (D-140).
    file(GLOB loader "${client}/bin/platform" "${client}/bin/platform.exe" "${client}/bin/*.dll")
    list(FILTER loader EXCLUDE REGEX "/platform_[^/]*$")
    file(COPY ${loader} DESTINATION "${delivery}/loaders/${target}")
endforeach()

if(NOT module)
    # По этому файлу сервер узнаёт поставку и проверяет её. Тот же формат у sha256sum --check.
    file(GLOB_RECURSE files RELATIVE "${delivery}" "${delivery}/*")
    list(SORT files)
    set(sums "")
    foreach(file IN LISTS files)
        file(SHA256 "${delivery}/${file}" hash)
        string(APPEND sums "${hash}  ${file}\n")
    endforeach()
    file(WRITE "${delivery}/SHA256SUMS" "${sums}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar czf "${OUTPUT}/${name}.tar.gz" "${name}"
    WORKING_DIRECTORY "${work}" COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE_RECURSE "${work}")
message(STATUS "${OUTPUT}/${name}.tar.gz")
