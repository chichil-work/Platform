platform_add_test(
    NAME platform_protocol_tests
    SOURCES
        RecordCodecTest.cpp
    LIBS
        platform::protocol
        platform_protocol_proto
)
