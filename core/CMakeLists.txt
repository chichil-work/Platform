add_library(platform_core STATIC
    include/platform/core/Version.hpp
    src/Version.cpp
)
add_library(platform::core ALIAS platform_core)

target_include_directories(platform_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(platform_core PRIVATE PLATFORM_VERSION="${PROJECT_VERSION}")
platform_set_warnings(platform_core)
platform_enable_sanitizers(platform_core)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
