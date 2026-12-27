# Пример модуля для платформы: заметки. Скопируйте каталог и замените example на имя своего модуля.
cmake_minimum_required(VERSION 3.22)
project(ExampleModule LANGUAGES CXX)

find_package(Platform REQUIRED)

# Общая часть: описания Record. Её загружают и сервер, и клиент.
add_library(platform_example SHARED
    shared/include/platform/example/ExampleModule.hpp
    shared/src/ExampleModule.cpp
)
# Record - каждый в своей паре файлов в records, список платформа собирает сама.
platform_add_records(platform_example
    MODULE_CLASS ExampleModule
    MODULE_HEADER platform/example/ExampleModule.hpp
    NAMESPACE platform::example
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shared/src/records"
    INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shared/include"
    HEADER_DIR platform/example/records
)
target_include_directories(platform_example PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/shared/include")
target_link_libraries(platform_example PUBLIC platform::kernel)
platform_set_warnings(platform_example)
platform_enable_sanitizers(platform_example)
platform_add_module(example
    VERSION 1.0.0
    SHARED_TARGET platform_example
    REQUIRES "platform >=0.0.1 <1"
)

# Серверная часть: обновления данных. В пакете для Windows сервера нет, там собирается только общая.
if(PLATFORM_BUILD_SERVER)
    add_library(platform_example_server SHARED
        server/include/platform/example/ExampleServerModule.hpp
        server/src/ExampleServerModule.cpp
    )
    target_include_directories(platform_example_server
        PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/server/include")
    target_link_libraries(platform_example_server PUBLIC platform::storage platform_example)
    platform_set_warnings(platform_example_server)
    platform_enable_sanitizers(platform_example_server)
    platform_add_server_module(example platform_example_server)
endif()
