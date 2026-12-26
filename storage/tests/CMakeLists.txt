platform_add_test(
    NAME platform_storage_tests
    SOURCES
        CompareTablesTest.cpp
        DatabaseServerTest.cpp
        PostgresDialectTest.cpp
        RecordListTest.cpp
        RecordStorageTest.cpp
        ReorganizationTest.cpp
        TableDefinitionTest.cpp
        TableRowsTest.cpp
    LIBS
        platform_storage_objects
        PkgConfig::libpqxx
)

# Тесты обращаются и к внутренним заголовкам.
target_include_directories(platform_storage_tests PRIVATE "${PROJECT_SOURCE_DIR}/storage/src")
