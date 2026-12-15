add_executable(platform_client
    src/main.cpp
)

target_link_libraries(platform_client PRIVATE platform::core)
