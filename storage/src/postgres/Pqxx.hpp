#pragma once

// Единственный способ подключать libpqxx: <pqxx/...> напрямую не включать.
// Зачем это нужно - в cmake/PlatformPqxx.cmake.

#include <source_location>
#include <version>

#if defined(PLATFORM_PQXX_NO_SOURCE_LOCATION)
#undef __cpp_lib_source_location
#endif

#include <pqxx/pqxx>
