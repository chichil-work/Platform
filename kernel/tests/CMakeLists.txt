platform_add_test(
    NAME platform_kernel_tests
    SOURCES
        UuidTest.cpp
        VersionTest.cpp
    LIBS platform::kernel
)

target_compile_definitions(platform_kernel_tests PRIVATE
    PLATFORM_EXPECTED_VERSION="${PROJECT_VERSION}"
)
