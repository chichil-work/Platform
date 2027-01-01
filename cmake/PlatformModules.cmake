# Модули (D-058). Модуль регистрирует себя сам: для нового модуля файлы платформы не правятся.
#
# platform_add_module(trade
#     VERSION 2.0.0
#     SHARED_TARGET platform_trade
#     REQUIRES "platform >=0.0.1 <1")
# if(PLATFORM_BUILD_SERVER)
#     ... цель platform_trade_server ...
#     platform_add_server_module(trade platform_trade_server)
# endif()
#
# SHARED_TARGET - общая часть модуля. Серверная часть есть, только когда собирается сервер (D-108).
# Клиентская, с формами, необязательна и есть, только когда собираются окна (D-149):
# platform_add_client_module(trade platform_trade_client). Все цели - SHARED: каждая часть - своя .so
# или .dll (D-118).
#
# VERSION - версия вида 2.3.0. REQUIRES - по строке на платформу и на каждый модуль, от которого он
# зависит, с допустимыми версиями: >= и <, вместе или по одному. PROVIDES - интерфейсы ядра, которые
# модуль реализует, например platform.print/1 (D-088). Всё это попадает в паспорт модуля.
#
# FOR_TESTS - модуль только для тестов платформы: лежит отдельно, программы его не видят.
#
# Модуль собирается в свой каталог lib/modules/ИМЯ: библиотеки и паспорт module.conf. Сервер и клиент
# загружают их оттуда, клиент - только общие части (D-058, D-118).
#
# Наружу из библиотек видны только точки входа, поэтому макросы экспорта классам модуля не нужны.
# Точка входа - один раз в исходниках своей цели, вне пространств имён:
#   PLATFORM_SHARED_MODULE(trade, platform::trade::TradeModule)
#   PLATFORM_SERVER_MODULE(trade, platform::trade::TradeServerModule)
#   PLATFORM_CLIENT_MODULE(trade, platform::trade::TradeForms)
function(platform_add_module name)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "FOR_TESTS" "VERSION;SHARED_TARGET" "REQUIRES;PROVIDES")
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
    if("${ARG_SHARED_TARGET}" STREQUAL "")
        message(FATAL_ERROR "Модуль ${name}: в platform_add_module не задан SHARED_TARGET")
    endif()
    if(NOT ARG_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        message(FATAL_ERROR "Модуль ${name}: нужна VERSION вида 2.3.0")
    endif()
    set(range "[0-9]+(\\.[0-9]+)?(\\.[0-9]+)?")
    foreach(requirement IN LISTS ARG_REQUIRES)
        if(NOT requirement MATCHES "^[a-z][a-z0-9]*( >=${range})?( <${range})?$")
            message(FATAL_ERROR "Модуль ${name}: в REQUIRES \"${requirement}\", "
                                "а нужно вида \"trade >=2 <3\"")
        endif()
    endforeach()
    if(NOT ARG_REQUIRES MATCHES "(^|;)platform ")
        message(FATAL_ERROR "Модуль ${name}: в REQUIRES нет версии платформы, "
                            "например \"platform >=0.0.1 <1\"")
    endif()
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name} добавлен дважды")
    endif()
    if(ARG_FOR_TESTS)
        set(folder "${CMAKE_BINARY_DIR}/test-modules/${name}")
    else()
        set(folder "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}/modules/${name}")
    endif()
    platform_check_module_target("${name}" "${ARG_SHARED_TARGET}" "${folder}")
    set_property(GLOBAL APPEND PROPERTY PLATFORM_MODULE_NAMES "${name}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_TARGET "${ARG_SHARED_TARGET}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_FOLDER "${folder}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_VERSION "${ARG_VERSION}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_REQUIRES "${ARG_REQUIRES}")
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_PROVIDES "${ARG_PROVIDES}")
endfunction()

# Цель части модуля - разделяемая библиотека в каталоге модуля, наружу видна только точка входа.
function(platform_check_module_target name target folder)
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "Модуль ${name}: нет цели \"${target}\"")
    endif()
    get_target_property(type "${target}" TYPE)
    if(NOT type STREQUAL "SHARED_LIBRARY")
        message(FATAL_ERROR "Модуль ${name}: цель ${target} должна быть SHARED: "
                            "add_library(${target} SHARED ...)")
    endif()
    platform_hide_symbols("${target}")
    # .dll - RUNTIME, .so - LIBRARY. Библиотека импорта .lib остаётся в lib: модулю она не нужна.
    set_target_properties("${target}" PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${folder}"
        RUNTIME_OUTPUT_DIRECTORY "${folder}"
        # Своё - рядом, платформа - в lib. Путей этого компьютера в модуле нет: его хеш уже в
        # паспорте, и при установке файл не меняется.
        BUILD_WITH_INSTALL_RPATH ON
        INSTALL_RPATH "$ORIGIN;$ORIGIN/../.."
    )
endfunction()

# Серверная часть модуля. Вызывать после его platform_add_module.
function(platform_add_server_module name target)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(NOT name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name}: сначала platform_add_module, "
                            "потом platform_add_server_module")
    endif()
    get_property(folder GLOBAL PROPERTY PLATFORM_MODULE_${name}_FOLDER)
    platform_check_module_target("${name}" "${target}" "${folder}")
    get_property(added GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET SET)
    if(added)
        message(FATAL_ERROR "Модуль ${name}: серверная часть добавлена дважды")
    endif()
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET "${target}")
endfunction()

# Клиентская часть модуля (D-149). Вызывать после его platform_add_module.
function(platform_add_client_module name target)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(NOT name IN_LIST names)
        message(FATAL_ERROR "Модуль ${name}: сначала platform_add_module, "
                            "потом platform_add_client_module")
    endif()
    get_property(key GLOBAL PROPERTY PLATFORM_BUILD_KEY_ui)
    if(NOT key)
        message(FATAL_ERROR "Модуль ${name}: клиентской части нужна platform_ui. Её нет в сборке с "
                            "PLATFORM_BUILD_DESKTOP=OFF и пока нет в пакете платформы")
    endif()
    get_property(folder GLOBAL PROPERTY PLATFORM_MODULE_${name}_FOLDER)
    platform_check_module_target("${name}" "${target}" "${folder}")
    get_property(added GLOBAL PROPERTY PLATFORM_MODULE_${name}_CLIENT_TARGET SET)
    if(added)
        message(FATAL_ERROR "Модуль ${name}: клиентская часть добавлена дважды")
    endif()
    set_property(GLOBAL PROPERTY PLATFORM_MODULE_${name}_CLIENT_TARGET "${target}")
endfunction()

# Модуль, от которого зависит этот, собран отдельно (D-132): он поставлен к платформе или в каталог
# из CMAKE_PREFIX_PATH. Вызывать после find_package(Platform):
#   platform_find_module(trade)
#   target_link_libraries(platform_acme PUBLIC platform::kernel platform::trade)
# Цель platform::trade - только открытые заголовки: функции модуля снаружи не видны (D-124).
# PLATFORM_trade_DIR - каталог с библиотеками и паспортом модуля, он нужен тестам.
function(platform_find_module name)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    if(name IN_LIST names OR TARGET "platform::${name}")
        message(FATAL_ERROR "Модуль ${name} в этом проекте уже есть, platform_find_module не нужен")
    endif()

    # Функция лежит в lib/cmake/Platform пакета.
    get_filename_component(platform "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../.." ABSOLUTE)
    set(prefixes ${CMAKE_PREFIX_PATH} "${platform}")
    list(REMOVE_DUPLICATES prefixes)
    set(found "")
    foreach(prefix IN LISTS prefixes)
        if(EXISTS "${prefix}/lib/modules/${name}/module.conf")
            set(found "${prefix}")
            break()
        endif()
    endforeach()
    if(NOT found)
        list(JOIN prefixes "\n  " prefixes)
        message(FATAL_ERROR "Модуль ${name} не найден. Поставьте его к платформе. "
                            "Каталог lib/modules/${name} искали в:\n  ${prefixes}")
    endif()
    set(folder "${found}/lib/modules/${name}")
    set(headers "${found}/include/modules/${name}")
    if(NOT IS_DIRECTORY "${headers}")
        message(FATAL_ERROR "Модуль ${name} поставлен без открытых заголовков, нет каталога "
                            "${headers}. Соберите его с этой платформой и поставьте заново")
    endif()

    # Поставили другую версию модуля - конфигурация запустится заново.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${folder}/module.conf")
    file(STRINGS "${folder}/module.conf" expected REGEX "^headers = ")
    platform_hash_headers(hash "${headers}")
    if(NOT expected STREQUAL "headers = ${hash}")
        message(FATAL_ERROR "Заголовки модуля ${name} не те, с которыми он собран: ${headers}. "
                            "Поставьте модуль заново")
    endif()

    add_library("platform::${name}" INTERFACE IMPORTED GLOBAL)
    set_target_properties("platform::${name}" PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${headers}"
        INTERFACE_LINK_LIBRARIES platform::kernel
    )
    set_property(GLOBAL PROPERTY PLATFORM_FOUND_MODULE_${name} "${hash}")
    set(PLATFORM_${name}_DIR "${folder}" PARENT_SCOPE)
endfunction()

# Создаёт паспорта всех модулей (D-088): файл module.conf рядом с библиотеками модуля. Вызывать один
# раз, после всех platform_add_module и platform_add_server_module. Цель platform_module_passports
# собирает модули вместе с паспортами.
function(platform_write_passports)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    foreach(name IN LISTS names)
        get_property(target GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_TARGET)
        get_target_property(dirs "${target}" INTERFACE_INCLUDE_DIRECTORIES)
        if(NOT dirs)
            set(dirs "")
        endif()
        platform_hash_headers(headers_${name} ${dirs})
    endforeach()

    set(script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/WriteModulePassport.cmake")
    set(passports "")
    foreach(name IN LISTS names)
        get_property(target GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_TARGET)
        get_property(serverTarget GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET)
        get_property(clientTarget GLOBAL PROPERTY PLATFORM_MODULE_${name}_CLIENT_TARGET)
        get_property(folder GLOBAL PROPERTY PLATFORM_MODULE_${name}_FOLDER)
        get_property(version GLOBAL PROPERTY PLATFORM_MODULE_${name}_VERSION)
        get_property(requires GLOBAL PROPERTY PLATFORM_MODULE_${name}_REQUIRES)
        get_property(provides GLOBAL PROPERTY PLATFORM_MODULE_${name}_PROVIDES)
        if(PLATFORM_BUILD_SERVER AND NOT serverTarget)
            message(FATAL_ERROR "Модуль ${name}: нет серверной части, "
                                "добавьте её вызовом platform_add_server_module")
        endif()

        # Заголовки модулей, с которыми он собран: имена и ключи их полей попали в его код.
        set(builtWith "")
        foreach(requirement IN LISTS requires)
            string(REGEX MATCH "^[a-z0-9]+" required "${requirement}")
            get_property(installed GLOBAL PROPERTY PLATFORM_FOUND_MODULE_${required})
            if(required IN_LIST names)
                list(APPEND builtWith "${required}:${headers_${required}}")
            elseif(installed)
                list(APPEND builtWith "${required}:${installed}")
            endif()
        endforeach()
        list(JOIN requires ", " requires)
        list(JOIN builtWith ", " builtWith)
        list(JOIN provides ", " provides)

        get_property(sharedKey GLOBAL PROPERTY PLATFORM_BUILD_KEY_kernel)
        string(CONCAT text
            "# Паспорт модуля (D-088). Создан при сборке, не править: с ним сверяются до загрузки.\n"
            "format = 1\n"
            "name = ${name}\n"
            "version = ${version}\n"
            "requires = ${requires}\n"
            "headers = ${headers_${name}}\n")
        if(builtWith)
            string(APPEND text "built_with = ${builtWith}\n")
        endif()
        if(provides)
            string(APPEND text "provides = ${provides}\n")
        endif()
        string(APPEND text "shared_key = ${sharedKey}\n")
        set(serverArgument "")
        if(serverTarget)
            get_property(serverKey GLOBAL PROPERTY PLATFORM_BUILD_KEY_storage)
            string(APPEND text "server_key = ${serverKey}\n")
            set(serverArgument "-DSERVER=$<TARGET_FILE:${serverTarget}>")
        endif()
        set(clientArgument "")
        if(clientTarget)
            get_property(clientKey GLOBAL PROPERTY PLATFORM_BUILD_KEY_ui)
            string(APPEND text "client_key = ${clientKey}\n")
            set(clientArgument "-DCLIENT=$<TARGET_FILE:${clientTarget}>")
        endif()
        set(template "${CMAKE_CURRENT_BINARY_DIR}/passports/${name}.conf")
        file(CONFIGURE OUTPUT "${template}" CONTENT "${text}" @ONLY)

        set(passport "${folder}/module.conf")
        add_custom_command(
            OUTPUT "${passport}"
            COMMAND "${CMAKE_COMMAND}"
                "-DTEMPLATE=${template}"
                "-DOUTPUT=${passport}"
                "-DSHARED=$<TARGET_FILE:${target}>"
                ${serverArgument}
                ${clientArgument}
                -P "${script}"
            DEPENDS "${target}" ${serverTarget} ${clientTarget} "${template}" "${script}"
            COMMENT "Writing passport of module ${name}"
            VERBATIM
        )
        list(APPEND passports "${passport}")
    endforeach()
    add_custom_target(platform_module_passports ALL DEPENDS ${passports})
endfunction()

# Для модулей, которые собираются с пакетом платформы: cmake --install кладёт в lib/modules/ИМЯ то,
# что нужно серверу и клиенту, а в include/modules/ИМЯ - открытые заголовки общей части: с ними
# собирают модули, которые зависят от этого (D-132). Вызывать после platform_write_passports.
function(platform_install_modules)
    get_property(names GLOBAL PROPERTY PLATFORM_MODULE_NAMES)
    foreach(name IN LISTS names)
        get_property(target GLOBAL PROPERTY PLATFORM_MODULE_${name}_SHARED_TARGET)
        get_property(serverTarget GLOBAL PROPERTY PLATFORM_MODULE_${name}_SERVER_TARGET)
        get_property(folder GLOBAL PROPERTY PLATFORM_MODULE_${name}_FOLDER)
        set(files "$<TARGET_FILE:${target}>")
        if(serverTarget)
            list(APPEND files "$<TARGET_FILE:${serverTarget}>")
        endif()
        get_property(clientTarget GLOBAL PROPERTY PLATFORM_MODULE_${name}_CLIENT_TARGET)
        if(clientTarget)
            list(APPEND files "$<TARGET_FILE:${clientTarget}>")
        endif()
        install(FILES ${files} "${folder}/module.conf" DESTINATION "lib/modules/${name}")

        set(headers "include/modules/${name}")
        # Заголовок, которого в модуле больше нет, не должен остаться от прежней установки.
        install(CODE "file(REMOVE_RECURSE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${headers}\")")
        get_target_property(dirs "${target}" INTERFACE_INCLUDE_DIRECTORIES)
        if(dirs)
            foreach(dir IN LISTS dirs)
                install(DIRECTORY "${dir}/" DESTINATION "${headers}"
                    FILES_MATCHING PATTERN "*.hpp")
            endforeach()
        endif()
    endforeach()
endfunction()
