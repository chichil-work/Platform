add_executable(platform_server
    src/main.cpp
)

target_link_libraries(platform_server PRIVATE platform::core)
