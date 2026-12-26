platform_add_test(
    NAME platform_kernel_tests
    SOURCES
        ChangeSetTest.cpp
        DateTest.cpp
        DateTimeTest.cpp
        DecimalTest.cpp
        DynamicLibraryTest.cpp
        FieldTypeTest.cpp
        ModuleTest.cpp
        PlatformModuleTest.cpp
        RecordDescriptorTest.cpp
        RecordEditsTest.cpp
        RecordTest.cpp
        SchemaTest.cpp
        TablePartTest.cpp
        UuidTest.cpp
    LIBS platform::kernel
)

# Модуль для тестов платформы. С тестами не компонуется, они загружают его.
add_library(platform_sample_module SHARED
    sample/SampleModule.cpp
    sample/SampleModule.hpp
)
target_link_libraries(platform_sample_module PRIVATE platform::kernel)
platform_set_warnings(platform_sample_module)
platform_enable_sanitizers(platform_sample_module)
platform_add_module(sample FOR_TESTS
    VERSION 1.2.0
    SHARED_TARGET platform_sample_module
    REQUIRES "platform >=0.0.1"
)
platform_test_loads(platform_kernel_tests platform_sample_module PLATFORM_SAMPLE_MODULE)
