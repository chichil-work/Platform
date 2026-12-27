# Общие настройки сборки платформы и модулей, которые собираются с её пакетом (D-126): вместе они
# работают, только если собраны одинаково. Подключать в корневом CMakeLists.txt.

get_property(isMultiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(isMultiConfig)
    # Ключ сборки в паспорте модуля - один на каталог сборки (D-118).
    message(FATAL_ERROR
        "Генератор ${CMAKE_GENERATOR} собирает несколько конфигураций сразу, а нужна одна. "
        "Используйте -G Ninja и задайте CMAKE_BUILD_TYPE")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Модули собираются в lib/modules/ИМЯ, под Windows .dll платформы лежат в bin.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

if(MSVC)
    # Исходники в UTF-8 без метки. Нужно и созданному коду, поэтому всем целям сразу.
    add_compile_options(/utf-8)
    # Windows 10 и новее (D-107), без макросов min и max и лишнего из windows.h.
    add_compile_definitions(_WIN32_WINNT=0x0A00 NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
