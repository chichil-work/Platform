# Клиентская библиотека: протокол (D-070) и рабочее место (D-096). Её используют platform_client и
# тесты. Код для ОС - в файлах с её именем в конце (D-110).
add_library(platform_client_core STATIC
    include/platform/client/AsyncConnection.hpp
    include/platform/client/Catalog.hpp
    include/platform/client/ClientModules.hpp
    include/platform/client/ConnectionTypes.hpp
    include/platform/client/ServerConnection.hpp
    include/platform/client/TaskQueue.hpp
    include/platform/client/UserFiles.hpp
    include/platform/client/Workspace.hpp
    src/AsyncConnection.cpp
    src/Catalog.cpp
    src/ClientModules.cpp
    src/Connect.cpp
    src/Connect.hpp
    src/ConnectionTypes.cpp
    src/DelayedTask.cpp
    src/DelayedTask.hpp
    src/Drafts.cpp
    src/Drafts.hpp
    src/OwnFiles.cpp
    src/OwnFiles.hpp
    src/Requests.cpp
    src/Requests.hpp
    src/ServerConnection.cpp
    src/TaskQueue.cpp
    src/UserFiles${CMAKE_SYSTEM_NAME}.cpp
    src/Workspace.cpp
)
add_library(platform::client_core ALIAS platform_client_core)

target_include_directories(platform_client_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(platform_client_core
    PUBLIC platform::kernel platform::passport platform::protocol
    PRIVATE platform::transport OpenSSL::SSL OpenSSL::Crypto Threads::Threads
)
# Имя клиента в поставке сервера (D-139): ОС и процессор. Пока собирается только x86_64.
string(TOLOWER "${CMAKE_SYSTEM_NAME}-x86_64" clientTarget)
set_source_files_properties(src/Requests.cpp PROPERTIES
    COMPILE_DEFINITIONS "PLATFORM_CLIENT_TARGET=\"${clientTarget}\""
)
platform_set_warnings(platform_client_core)
platform_asio_sources(src/AsyncConnection.cpp src/Connect.cpp src/ServerConnection.cpp)
platform_enable_sanitizers(platform_client_core)

# Консоль отдельной библиотекой: её вызывает и тест.
add_library(platform_client_console STATIC
    src/CatalogPages.cpp
    src/CatalogPages.hpp
    src/Console.cpp
    src/Console.hpp
    src/ConsoleInput.cpp
    src/ConsoleInput.hpp
    src/RecordText.cpp
    src/RecordText.hpp
)
add_library(platform::client_console ALIAS platform_client_console)

target_include_directories(platform_client_console PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(platform_client_console PUBLIC platform::client_core)
platform_set_warnings(platform_client_console)
platform_enable_sanitizers(platform_client_console)

add_executable(platform_client
    src/main.cpp
    src/Terminal.hpp
    src/Terminal${CMAKE_SYSTEM_NAME}.cpp
)

target_link_libraries(platform_client PRIVATE platform::client_console)
platform_use_utf8(platform_client)
platform_set_warnings(platform_client)
platform_enable_sanitizers(platform_client)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
