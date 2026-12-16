add_executable(platform_server
    src/main.cpp
)

target_link_libraries(platform_server PRIVATE platform::kernel platform::storage)
platform_set_warnings(platform_server)
platform_enable_sanitizers(platform_server)
