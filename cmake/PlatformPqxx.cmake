# Находит libpqxx и даёт цель PkgConfig::libpqxx.

find_package(PkgConfig REQUIRED)
pkg_check_modules(libpqxx REQUIRED IMPORTED_TARGET GLOBAL libpqxx>=7.7)

# Заголовки libpqxx 7.8 в C++20 добавляют в исключения std::source_location, даже если сама
# библиотека собрана без него (так в Ubuntu 24.04). Тогда программа не компонуется.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_LIBRARIES PkgConfig::libpqxx)
check_cxx_source_compiles([[
#include <pqxx/pqxx>
int main() { throw pqxx::usage_error("test"); }
]] PLATFORM_PQXX_HEADERS_MATCH_LIBRARY)
unset(CMAKE_REQUIRED_LIBRARIES)

if(NOT PLATFORM_PQXX_HEADERS_MATCH_LIBRARY)
    # Учитывается в storage/src/postgres/Pqxx.hpp.
    target_compile_definitions(PkgConfig::libpqxx INTERFACE PLATFORM_PQXX_NO_SOURCE_LOCATION)
endif()
