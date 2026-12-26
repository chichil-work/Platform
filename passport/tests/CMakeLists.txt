platform_add_test(
    NAME platform_passport_tests
    SOURCES
        ModuleCatalogTest.cpp
        PassportTest.cpp
    LIBS platform::passport
)
platform_test_modules(platform_passport_tests)
# TestFolder.hpp.
target_include_directories(platform_passport_tests PRIVATE "${PROJECT_SOURCE_DIR}/client/tests")
