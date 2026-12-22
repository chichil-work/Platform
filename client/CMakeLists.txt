# Клиентская библиотека протокола (D-070): её используют platform_client и тесты.
add_library(platform_client_core STATIC
    include/platform/client/ServerConnection.hpp
    src/ServerConnection.cpp
)
add_library(platform::client_core ALIAS platform_client_core)

target_include_directories(platform_client_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(platform_client_core
    PUBLIC platform::kernel platform::protocol
    PRIVATE platform::transport
)
platform_set_warnings(platform_client_core)
platform_asio_sources(src/ServerConnection.cpp)
platform_enable_sanitizers(platform_client_core)

add_executable(platform_client
    src/main.cpp
)

target_link_libraries(platform_client PRIVATE platform::client_core)
platform_set_warnings(platform_client)
platform_enable_sanitizers(platform_client)
