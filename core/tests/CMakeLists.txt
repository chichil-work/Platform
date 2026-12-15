platform_add_test(
    NAME platform_core_tests
    SOURCES VersionTest.cpp
    LIBS platform::core
)

target_compile_definitions(platform_core_tests PRIVATE
    PLATFORM_EXPECTED_VERSION="${PROJECT_VERSION}"
)
