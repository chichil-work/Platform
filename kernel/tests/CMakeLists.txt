platform_add_test(
    NAME platform_kernel_tests
    SOURCES
        ChangeSetTest.cpp
        DateTest.cpp
        DateTimeTest.cpp
        DecimalTest.cpp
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
