add_library(platform_storage STATIC
    include/platform/storage/ApplyMigrations.hpp
    include/platform/storage/CompareTables.hpp
    include/platform/storage/Connection.hpp
    include/platform/storage/DatabaseEngine.hpp
    include/platform/storage/DatabaseServer.hpp
    include/platform/storage/DraftMigrations.hpp
    include/platform/storage/Migration.hpp
    include/platform/storage/RecordStorage.hpp
    include/platform/storage/SqlDialect.hpp
    include/platform/storage/StorageError.hpp
    include/platform/storage/TableDefinition.hpp
    include/platform/storage/Transaction.hpp
    src/ApplyMigrations.cpp
    src/CompareTables.cpp
    src/DatabaseServer.cpp
    src/DraftMigrations.cpp
    src/FieldTypeText.cpp
    src/FieldTypeText.hpp
    src/Hash.hpp
    src/MigrationStepInfo.cpp
    src/MigrationStepInfo.hpp
    src/Overloaded.hpp
    src/RecordStorage.cpp
    src/TableDefinition.cpp
    src/TranslateErrors.hpp
    src/ValueText.cpp
    src/ValueText.hpp
    src/ValidateMigrations.cpp
    src/ValidateMigrations.hpp
    src/postgres/PostgresConnection.cpp
    src/postgres/PostgresConnection.hpp
    src/postgres/PostgresDialect.cpp
    src/postgres/PostgresDialect.hpp
    src/postgres/PostgresServer.cpp
    src/postgres/PostgresServer.hpp
    src/postgres/PostgresTransaction.cpp
    src/postgres/PostgresTransaction.hpp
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
