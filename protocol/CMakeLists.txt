set(protoRoot "${CMAKE_CURRENT_SOURCE_DIR}/proto")
set(generatedRoot "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(protoNames envelope records server_info)
set(protoFiles "")
set(generatedFiles "")
foreach(name IN LISTS protoNames)
    list(APPEND protoFiles "${protoRoot}/platform/protocol/${name}.proto")
    list(APPEND generatedFiles
        "${generatedRoot}/platform/protocol/${name}.pb.cc"
        "${generatedRoot}/platform/protocol/${name}.pb.h"
    )
endforeach()

file(MAKE_DIRECTORY "${generatedRoot}")
add_custom_command(
    OUTPUT ${generatedFiles}
    COMMAND protobuf::protoc
        "--proto_path=${protoRoot}"
        "--cpp_out=${generatedRoot}"
        ${protoFiles}
    DEPENDS ${protoFiles} protobuf::protoc
    COMMENT "Generating C++ from protocol/*.proto"
    VERBATIM
)

# Сгенерированный код не наш: строгие предупреждения к нему не применяются.
add_library(platform_protocol_proto STATIC ${generatedFiles})
target_include_directories(platform_protocol_proto SYSTEM PUBLIC "${generatedRoot}")
target_link_libraries(platform_protocol_proto PUBLIC protobuf::libprotobuf)
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    # Protobuf сам берёт смещения полей в таких классах, а Clang предупреждает об этом и без флагов.
    target_compile_options(platform_protocol_proto PRIVATE -Wno-invalid-offsetof)
endif()

add_library(platform_protocol STATIC
    include/platform/protocol/Protocol.hpp
    include/platform/protocol/RecordCodec.hpp
    include/platform/protocol/UuidBytes.hpp
    src/Protocol.cpp
    src/RecordCodec.cpp
    src/UuidBytes.cpp
)
add_library(platform::protocol ALIAS platform_protocol)

target_include_directories(platform_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(platform_protocol
    PUBLIC platform::kernel
    PRIVATE platform_protocol_proto OpenSSL::Crypto
)
platform_set_warnings(platform_protocol)
platform_enable_sanitizers(platform_protocol)

# Сообщения поверх TCP + TLS (D-063). Отдельно от platform_protocol: Asio и protobuf видны в
# заголовке, поэтому подключать только PRIVATE.
add_library(platform_transport STATIC
    include/platform/protocol/MessageChannel.hpp
    include/platform/protocol/RecordMessages.hpp
    src/MessageChannel.cpp
)
add_library(platform::transport ALIAS platform_transport)
target_link_libraries(platform_transport
    PUBLIC platform::protocol platform_protocol_proto Boost::headers OpenSSL::SSL Threads::Threads
)
platform_set_warnings(platform_transport)
platform_asio_sources(src/MessageChannel.cpp)
platform_enable_sanitizers(platform_transport)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
