add_library(platform_kernel STATIC
    include/platform/kernel/ChangeSet.hpp
    include/platform/kernel/Date.hpp
    include/platform/kernel/DateTime.hpp
    include/platform/kernel/Decimal.hpp
    include/platform/kernel/Error.hpp
    include/platform/kernel/FieldKey.hpp
    include/platform/kernel/FieldType.hpp
    include/platform/kernel/FieldValues.hpp
    include/platform/kernel/Module.hpp
    include/platform/kernel/PlatformModule.hpp
    include/platform/kernel/PlatformRole.hpp
    include/platform/kernel/PlatformUser.hpp
    include/platform/kernel/Record.hpp
    include/platform/kernel/RecordDescriptor.hpp
    include/platform/kernel/RecordEdits.hpp
    include/platform/kernel/RecordList.hpp
    include/platform/kernel/RecordSnapshot.hpp
    include/platform/kernel/Schema.hpp
    include/platform/kernel/SchemaBuilder.hpp
    include/platform/kernel/TablePart.hpp
    include/platform/kernel/Uuid.hpp
    include/platform/kernel/Value.hpp
    include/platform/kernel/ValueText.hpp
    include/platform/kernel/Version.hpp
    src/ChangeSet.cpp
    src/Date.cpp
    src/DateTime.cpp
    src/DateTimeText.hpp
    src/Decimal.cpp
    src/FieldType.cpp
    src/FieldValues.cpp
    src/Module.cpp
    src/PlatformModule.cpp
    src/PlatformRole.cpp
    src/PlatformUser.cpp
    src/Record.cpp
    src/RecordDescriptor.cpp
    src/RecordEdits.cpp
    src/Schema.cpp
    src/SchemaBuilder.cpp
    src/TablePart.cpp
    src/Uuid.cpp
    src/ValueText.cpp
    src/Version.cpp
)
add_library(platform::kernel ALIAS platform_kernel)

target_include_directories(platform_kernel PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(platform_kernel PRIVATE PLATFORM_VERSION="${PROJECT_VERSION}")
platform_set_warnings(platform_kernel)
platform_enable_sanitizers(platform_kernel)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
