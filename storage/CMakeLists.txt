add_library(platform_storage STATIC
    include/platform/storage/Connection.hpp
    include/platform/storage/DatabaseServer.hpp
    include/platform/storage/SqlDialect.hpp
    include/platform/storage/StorageError.hpp
    include/platform/storage/TableDefinition.hpp
    src/DatabaseServer.cpp
    src/TableDefinition.cpp
    src/TranslateErrors.hpp
    src/postgres/PostgresConnection.cpp
    src/postgres/PostgresConnection.hpp
    src/postgres/PostgresDialect.cpp
    src/postgres/PostgresDialect.hpp
    src/postgres/PostgresServer.cpp
    src/postgres/PostgresServer.hpp
    src/postgres/Pqxx.hpp
)
add_library(platform::storage ALIAS platform_storage)

target_include_directories(platform_storage PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(platform_storage
    PUBLIC platform::kernel
    PRIVATE PkgConfig::libpqxx
)
platform_set_warnings(platform_storage)
platform_enable_sanitizers(platform_storage)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
