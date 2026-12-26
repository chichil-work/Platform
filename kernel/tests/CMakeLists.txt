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

# Модуль, который тест загружает по файлу. Вместе с тестом не компонуется.
add_library(platform_sample_module SHARED
    sample/SampleModule.cpp
    sample/SampleModule.hpp
)
target_link_libraries(platform_sample_module PRIVATE platform::kernel)
platform_hide_symbols(platform_sample_module)
platform_set_warnings(platform_sample_module)
platform_enable_sanitizers(platform_sample_module)
platform_test_loads(platform_kernel_tests platform_sample_module PLATFORM_SAMPLE_MODULE)
