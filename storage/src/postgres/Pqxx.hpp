#pragma once

// Единственный способ подключать libpqxx: <pqxx/...> напрямую не включать.
// Здесь всё, что зависит от её версии: в Ubuntu 24.04 это 7.8, в 26.04 - 7.10.
// Про source_location - в cmake/PlatformPqxx.cmake.

#include <source_location>
#include <string>
#include <version>

#if defined(PLATFORM_PQXX_NO_SOURCE_LOCATION)
#undef __cpp_lib_source_location
#endif

#include <pqxx/version>

#if PQXX_VERSION_MAJOR > 7 || (PQXX_VERSION_MAJOR == 7 && PQXX_VERSION_MINOR >= 10)
#define PLATFORM_PQXX_7_10
// В заголовках 7.10 есть глобальные строки pqxx::type_name, такие же есть в libpqxx.so. GCC 15
// делает их общими, и каждая создаётся и удаляется дважды: программа падает при выходе. С другим
// именем у программы свои строки, а библиотека обращается только к своим.
#define type_name platform_type_name
#endif

#include <pqxx/pqxx>

#if defined(PLATFORM_PQXX_7_10)
#undef type_name
#endif

namespace platform::storage::postgres {

// Запрос с параметрами. В 7.10 exec_params объявлена устаревшей, а в 7.8 замены ещё нет.
inline pqxx::result execWithParameters(pqxx::transaction_base& transaction, const std::string& sql,
                                       const pqxx::params& parameters) {
#if defined(PLATFORM_PQXX_7_10)
    return transaction.exec(sql, parameters);
#else
    return transaction.exec_params(sql, parameters);
#endif
}

} // namespace platform::storage::postgres
