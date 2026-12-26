cmake_minimum_required(VERSION 3.22)

# Проверка стоит до project(), чтобы не запускать поиск компилятора впустую.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR
        "Сборка в каталоге исходников (in-source build) запрещена. "
        "Используйте пресеты: cmake --preset debug. "
        "Удалите созданные в корне CMakeCache.txt и CMakeFiles/.")
endif()

project(Platform VERSION 0.0.1 LANGUAGES CXX)

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/modules/CMakeLists.txt")
    message(FATAL_ERROR
        "Каталог modules пуст: это отдельный репозиторий, подключённый сабмодулем. "
        "Выполните git submodule update --init")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_property(isMultiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT isMultiConfig AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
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
if(WIN32 AND PLATFORM_BUILD_SERVER)
    message(FATAL_ERROR "Сервер под Windows пока не собирается: уберите PLATFORM_BUILD_SERVER")
endif()
# Модули вне репозитория платформы (D-058): каталоги через ";", в каждом свой CMakeLists.txt.
set(PLATFORM_MODULE_DIRS "" CACHE STRING "Каталоги модулей вне репозитория платформы")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

if(MSVC)
    # Исходники в UTF-8 без метки. Нужно и созданному коду, поэтому всем целям сразу.
    add_compile_options(/utf-8)
    # Windows 10 и новее (D-107), без макросов min и max и лишнего из windows.h.
    add_compile_definitions(_WIN32_WINNT=0x0A00 NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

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

add_subdirectory(kernel)
add_subdirectory(passport)
add_subdirectory(protocol)
if(PLATFORM_BUILD_SERVER)
    add_subdirectory(storage)
endif()
add_subdirectory(modules)
foreach(moduleDir IN LISTS PLATFORM_MODULE_DIRS)
    get_filename_component(absoluteDir "${moduleDir}" ABSOLUTE)
    if(NOT EXISTS "${absoluteDir}/CMakeLists.txt")
        message(FATAL_ERROR "PLATFORM_MODULE_DIRS: нет ${absoluteDir}/CMakeLists.txt")
    endif()
    get_filename_component(moduleName "${absoluteDir}" NAME)
    add_subdirectory("${absoluteDir}" "${CMAKE_BINARY_DIR}/external/${moduleName}")
endforeach()
if(PLATFORM_BUILD_SERVER)
    add_subdirectory(server)
endif()
add_subdirectory(client)
# После всех модулей, в том числе тестовых.
platform_write_passports()
