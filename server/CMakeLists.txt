# Формат файла резервной копии (D-075).
set(protoRoot "${CMAKE_CURRENT_SOURCE_DIR}/proto")
set(generatedRoot "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(protoFile "${protoRoot}/platform/server/backup.proto")
set(generatedFiles
    "${generatedRoot}/platform/server/backup.pb.cc"
    "${generatedRoot}/platform/server/backup.pb.h"
)

file(MAKE_DIRECTORY "${generatedRoot}")
add_custom_command(
    OUTPUT ${generatedFiles}
    COMMAND protobuf::protoc
        "--proto_path=${protoRoot}"
        "--cpp_out=${generatedRoot}"
        "${protoFile}"
    DEPENDS "${protoFile}" protobuf::protoc
    COMMENT "Generating C++ from backup.proto"
    VERBATIM
)

# Сгенерированный код не наш: строгие предупреждения к нему не применяются.
add_library(platform_server_backup_proto STATIC ${generatedFiles})
target_include_directories(platform_server_backup_proto SYSTEM PUBLIC "${generatedRoot}")
target_link_libraries(platform_server_backup_proto PUBLIC protobuf::libprotobuf)

# Функции сервера отдельно от main: их вызывают команды, тесты, а позже и менеджер сервера.
add_library(platform_server_core STATIC
    src/BackgroundRun.cpp
    src/BackgroundRun.hpp
    src/BackupFile.cpp
    src/BackupFile.hpp
    src/Base64.cpp
    src/Base64.hpp
    src/CommandLine.cpp
    src/CommandLine.hpp
    src/CommitChanges.cpp
    src/CommitChanges.hpp
    src/ConfiguredModules.cpp
    src/ConfiguredModules.hpp
    src/ConnectionPool.cpp
    src/ConnectionPool.hpp
    src/Fetch.cpp
    src/Fetch.hpp
    src/InfobaseManager.cpp
    src/InfobaseManager.hpp
    src/InfobaseModules.hpp
    src/InfobaseRegistry.cpp
    src/InfobaseRegistry.hpp
    src/InstalledModules.cpp
    src/InstalledModules.hpp
    src/List.cpp
    src/List.hpp
    src/Login.cpp
    src/Login.hpp
    src/LoginAttempts.cpp
    src/LoginAttempts.hpp
    src/NetworkServer.cpp
    src/NetworkServer.hpp
    src/network/Notifications.cpp
    src/network/Notifications.hpp
    src/network/Replies.cpp
    src/network/Replies.hpp
    src/network/RunOnWorkers.hpp
    src/network/ServedInfobase.cpp
    src/network/ServedInfobase.hpp
    src/network/Session.cpp
    src/network/Session.hpp
    src/network/StopSignalsBlock.hpp
    src/OpenForms.cpp
    src/OpenForms.hpp
    src/Password.cpp
    src/Password.hpp
    src/PlatformUpdates.cpp
    src/PlatformUpdates.hpp
    src/Postponed.cpp
    src/Postponed.hpp
    src/ServerProcess.cpp
    src/ServerProcess.hpp
    src/Settings.cpp
    src/Settings.hpp
)
add_library(platform::server_core ALIAS platform_server_core)

target_include_directories(platform_server_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
# Threads: пул подключений берут из разных потоков, main ждёт сигнала через pthread_sigmask.
target_link_libraries(platform_server_core
    PUBLIC platform::kernel platform::passport platform::protocol platform::storage
        Threads::Threads
    PRIVATE platform::transport platform_server_backup_proto OpenSSL::Crypto
)
platform_set_warnings(platform_server_core)
platform_asio_sources(src/NetworkServer.cpp src/network/Notifications.cpp
    src/network/ServedInfobase.cpp src/network/Session.cpp)
platform_enable_sanitizers(platform_server_core)

add_executable(platform_server
    src/main.cpp
)

target_link_libraries(platform_server PRIVATE platform::server_core)
platform_set_warnings(platform_server)
platform_enable_sanitizers(platform_server)
# Программа с модулями не компонуется: она загружает их из lib/modules (D-058).
add_dependencies(platform_server platform_module_passports)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
