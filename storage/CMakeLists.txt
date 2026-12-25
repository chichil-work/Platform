add_library(platform_storage STATIC
    include/platform/storage/AccessRights.hpp
    include/platform/storage/Accounts.hpp
    include/platform/storage/ColumnMove.hpp
    include/platform/storage/CompareTables.hpp
    include/platform/storage/Connection.hpp
    include/platform/storage/DatabaseEngine.hpp
    include/platform/storage/DatabaseServer.hpp
    include/platform/storage/ModuleEntry.hpp
    include/platform/storage/OpenForms.hpp
    include/platform/storage/Postponed.hpp
    include/platform/storage/RecordList.hpp
    include/platform/storage/RecordStorage.hpp
    include/platform/storage/Reorganization.hpp
    include/platform/storage/ServerModule.hpp
    include/platform/storage/SqlDialect.hpp
    include/platform/storage/StorageError.hpp
    include/platform/storage/TableDefinition.hpp
    include/platform/storage/TableRows.hpp
    include/platform/storage/Transaction.hpp
    src/AccessRights.cpp
    src/Accounts.cpp
    src/ColumnMove.cpp
    src/CompareTables.cpp
    src/DatabaseServer.cpp
    src/FieldTypeText.cpp
    src/FieldTypeText.hpp
    src/Hash.hpp
    src/Overloaded.hpp
    src/OpenForms.cpp
    src/Postponed.cpp
    src/RecordList.cpp
    src/RecordStorage.cpp
    src/Reorganization.cpp
    src/TableDefinition.cpp
    src/TableRows.cpp
    src/TranslateErrors.hpp
    src/ValueText.cpp
    src/ValueText.hpp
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
