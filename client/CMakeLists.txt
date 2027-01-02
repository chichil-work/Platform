# Клиентская библиотека: протокол (D-070) и рабочее место (D-096). Её используют platform_client и
# тесты. Код для ОС - в файлах с её именем в конце (D-110).
add_library(platform_client_core STATIC
    include/platform/client/AsyncConnection.hpp
    include/platform/client/Catalog.hpp
    include/platform/client/ClientModules.hpp
    include/platform/client/ClientSession.hpp
    include/platform/client/CommandAddress.hpp
    include/platform/client/ConnectionList.hpp
    include/platform/client/ConnectionTypes.hpp
    include/platform/client/RestartCode.hpp
    include/platform/client/ServerConnection.hpp
    include/platform/client/TaskQueue.hpp
    include/platform/client/UserFiles.hpp
    include/platform/client/Workspace.hpp
    src/AsyncConnection.cpp
    src/Catalog.cpp
    include/platform/client/Tabs.hpp
    src/Tabs.cpp
    include/platform/client/PagedList.hpp
    src/PagedList.cpp
    include/platform/client/ListFilter.hpp
    src/ListFilter.cpp
    src/ClientModules.cpp
    src/ClientSession.cpp
    src/CommandAddress.cpp
    src/ConnectionList.cpp
    src/Connect.cpp
    src/Connect.hpp
    src/ConnectionTypes.cpp
    src/DelayedTask.cpp
    src/DelayedTask.hpp
    src/DeliveryConnection.cpp
    src/DeliveryConnection.hpp
    src/DeliveryRequests.cpp
    src/DeliveryRequests.hpp
    src/Drafts.cpp
    src/Drafts.hpp
    src/InstallClient.cpp
    src/InstallClient.hpp
    src/OwnFiles.cpp
    src/OwnFiles.hpp
    src/Requests.cpp
    src/Requests.hpp
    src/RunProgram.hpp
    src/RunProgram${CMAKE_SYSTEM_NAME}.cpp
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
set_source_files_properties(src/DeliveryRequests.cpp PROPERTIES
    COMPILE_DEFINITIONS "PLATFORM_CLIENT_TARGET=\"${clientTarget}\""
)
platform_set_warnings(platform_client_core)
platform_asio_sources(src/AsyncConnection.cpp src/Connect.cpp src/DeliveryConnection.cpp
    src/ServerConnection.cpp)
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

# Загрузчик (D-121, D-140). Из библиотеки берёт только то, чему не нужна platform_kernel: рядом с ним
# на компьютере пользователя её нет. Проверяет это тест Package.BuildsModule.
add_executable(platform_loader
    src/loader.cpp
    src/Terminal.hpp
    src/Terminal${CMAKE_SYSTEM_NAME}.cpp
)
set_target_properties(platform_loader PROPERTIES OUTPUT_NAME platform)
target_include_directories(platform_loader PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(platform_loader PRIVATE platform::client_core platform::transport)
target_compile_definitions(platform_loader PRIVATE
    PLATFORM_VERSION="${PROJECT_VERSION}"
    PLATFORM_CLIENT_PROGRAM="platform_client${CMAKE_EXECUTABLE_SUFFIX}"
)
if(NOT WIN32)
    target_link_options(platform_loader PRIVATE LINKER:--as-needed)
endif()
platform_use_utf8(platform_loader)
platform_set_warnings(platform_loader)
platform_asio_sources(src/loader.cpp)
platform_enable_sanitizers(platform_loader)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
