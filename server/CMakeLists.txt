# Функции сервера отдельно от main: их вызывают команды, тесты, а позже и менеджер сервера.
add_library(platform_server_core STATIC
    src/CommandLine.cpp
    src/CommandLine.hpp
    src/ConnectionPool.cpp
    src/ConnectionPool.hpp
    src/InfobaseManager.cpp
    src/InfobaseManager.hpp
    src/InstalledModules.cpp
    src/InstalledModules.hpp
    src/ModuleEntries.hpp
    src/PlatformUpdates.cpp
    src/PlatformUpdates.hpp
    src/Settings.cpp
    src/Settings.hpp
)
add_library(platform::server_core ALIAS platform_server_core)

target_include_directories(platform_server_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
# Пул подключений берут из разных потоков, main ждёт сигнала через pthread_sigmask.
find_package(Threads REQUIRED)
target_link_libraries(platform_server_core
    PUBLIC platform::kernel platform::storage Threads::Threads
)
# Все модули, которые добавил platform_add_module (D-058).
platform_link_modules(platform_server_core)
platform_set_warnings(platform_server_core)
platform_enable_sanitizers(platform_server_core)

add_executable(platform_server
    src/main.cpp
)

target_link_libraries(platform_server PRIVATE platform::server_core)
platform_set_warnings(platform_server)
platform_enable_sanitizers(platform_server)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
