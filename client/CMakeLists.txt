add_executable(platform_client
    src/main.cpp
)

target_link_libraries(platform_client PRIVATE platform::kernel)
platform_set_warnings(platform_client)
platform_enable_sanitizers(platform_client)
