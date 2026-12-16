set(protoRoot "${CMAKE_CURRENT_SOURCE_DIR}/proto")
set(generatedRoot "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(protoFile "${protoRoot}/platform/protocol/records.proto")
set(generatedFiles
    "${generatedRoot}/platform/protocol/records.pb.cc"
    "${generatedRoot}/platform/protocol/records.pb.h"
)

file(MAKE_DIRECTORY "${generatedRoot}")
add_custom_command(
    OUTPUT ${generatedFiles}
    COMMAND protobuf::protoc
        "--proto_path=${protoRoot}"
        "--cpp_out=${generatedRoot}"
        "${protoFile}"
    DEPENDS "${protoFile}" protobuf::protoc
    COMMENT "Generating C++ from records.proto"
    VERBATIM
)

# Сгенерированный код не наш: строгие предупреждения к нему не применяются.
add_library(platform_protocol_proto STATIC ${generatedFiles})
target_include_directories(platform_protocol_proto SYSTEM PUBLIC "${generatedRoot}")
target_link_libraries(platform_protocol_proto PUBLIC protobuf::libprotobuf)

add_library(platform_protocol STATIC
    include/platform/protocol/RecordCodec.hpp
    src/RecordCodec.cpp
)
add_library(platform::protocol ALIAS platform_protocol)

target_include_directories(platform_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(platform_protocol
    PUBLIC platform::kernel
    PRIVATE platform_protocol_proto
)
platform_set_warnings(platform_protocol)
platform_enable_sanitizers(platform_protocol)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
