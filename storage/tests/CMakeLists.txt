platform_add_test(
    NAME platform_storage_tests
    SOURCES
        ApplyMigrationsTest.cpp
        CompareTablesTest.cpp
        DatabaseServerTest.cpp
        MigrationValidationTest.cpp
        PostgresDialectTest.cpp
        RecordStorageTest.cpp
        TableDefinitionTest.cpp
    LIBS
        platform::storage
        PkgConfig::libpqxx
)

# Тесты обращаются и к внутренним заголовкам.
target_include_directories(platform_storage_tests PRIVATE "${PROJECT_SOURCE_DIR}/storage/src")
