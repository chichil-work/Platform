# Паспорта модулей (D-088): каталог модулей сверяется с программой до того, как загружен их код. Для
# сервера и клиента. Модулям эта библиотека не нужна, поэтому она остаётся внутри программ (D-118).
add_library(platform_passport STATIC
    include/platform/passport/FileHash.hpp
    include/platform/passport/KeyValueText.hpp
    include/platform/passport/ModuleCatalog.hpp
    include/platform/passport/ModuleLoader.hpp
    include/platform/passport/Passport.hpp
    src/FileHash.cpp
    src/KeyValueText.cpp
    src/ModuleCatalog.cpp
    src/ModuleLoader.cpp
    src/Passport.cpp
    src/ProgramFile.hpp
    src/ProgramFile${CMAKE_SYSTEM_NAME}.cpp
)
add_library(platform::passport ALIAS platform_passport)

target_include_directories(platform_passport PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(platform_passport
    PUBLIC platform::kernel
    PRIVATE OpenSSL::Crypto
)
platform_set_warnings(platform_passport)
platform_enable_sanitizers(platform_passport)

if(PLATFORM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
