cmake_minimum_required(VERSION 3.22)

# Проверка стоит до project(), чтобы не запускать поиск компилятора впустую.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR
        "Сборка в каталоге исходников (in-source build) запрещена. "
        "Используйте пресеты: cmake --preset debug. "
        "Удалите созданные в корне CMakeCache.txt и CMakeFiles/.")
endif()

project(Platform VERSION 0.0.1 LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# Программы ищут свои библиотеки рядом, в ../lib: каталоги bin и lib вместе можно перенести. Под
# Windows .dll лежат в bin.
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)

option(PLATFORM_BUILD_TESTS "Собирать тесты" ON)
option(PLATFORM_FETCH_DEPENDENCIES "Скачивать зависимости, которых нет в системе" ON)
# Без сервера не нужны PostgreSQL и libpqxx (D-108). Под Windows сервера пока нет (D-112).
if(WIN32)
    set(serverByDefault OFF)
else()
    set(serverByDefault ON)
endif()
option(PLATFORM_BUILD_SERVER "Собирать сервер и хранилище" ${serverByDefault})
option(PLATFORM_BUILD_DESKTOP "Собирать клиента с окнами, нужен Qt" ON)
if(WIN32 AND PLATFORM_BUILD_SERVER)
    message(FATAL_ERROR "Сервер под Windows пока не собирается: уберите PLATFORM_BUILD_SERVER")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

include(PlatformCompiler)
include(PlatformWarnings)
include(PlatformSanitizers)
include(PlatformLibraries)
include(PlatformBuildKey)
include(PlatformRecords)
include(PlatformModules)
include(PlatformUtf8)

if(PLATFORM_BUILD_TESTS)
    enable_testing()
    include(PlatformTesting)
endif()

# Здесь, а не в подкаталогах: найденные цели нужны всем, кто линкуется с нашими библиотеками.
find_package(Protobuf REQUIRED)
find_package(OpenSSL 3.0 REQUIRED)
# Только заголовки: Asio (D-063).
find_package(Boost 1.81 REQUIRED)
find_package(Threads REQUIRED)
if(PLATFORM_BUILD_SERVER)
    include(PlatformPqxx)
endif()
if(PLATFORM_BUILD_DESKTOP)
    find_package(Qt6 6.4 COMPONENTS Widgets)
    if(NOT Qt6_FOUND)
        message(FATAL_ERROR
            "Не найден Qt 6.4 или новее. Ubuntu: пакеты qt6-base-dev и qt6-translations-l10n. "
            "Windows: docs/guide.html, раздел «Машина с Windows», «Qt». "
            "Без клиента с окнами: -DPLATFORM_BUILD_DESKTOP=OFF")
    endif()
endif()

add_subdirectory(kernel)
add_subdirectory(passport)
add_subdirectory(protocol)
if(PLATFORM_BUILD_SERVER)
    add_subdirectory(storage)
    add_subdirectory(server)
endif()
add_subdirectory(client)
if(PLATFORM_BUILD_DESKTOP)
    add_subdirectory(ui)
endif()
# Здесь собираются только модули для тестов, остальные - с пакетом платформы (D-126).
platform_write_passports()
include(PlatformPackage)
