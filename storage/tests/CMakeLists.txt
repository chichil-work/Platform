platform_add_test(
    NAME platform_storage_tests
    SOURCES
        DatabaseServerTest.cpp
        PostgresDialectTest.cpp
        TableDefinitionTest.cpp
    LIBS
        platform::storage
        PkgConfig::libpqxx
)

# Тесты реализации PostgreSQL обращаются к её внутренним заголовкам.
target_include_directories(platform_storage_tests PRIVATE "${PROJECT_SOURCE_DIR}/storage/src")
