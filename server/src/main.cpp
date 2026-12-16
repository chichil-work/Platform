#include <platform/kernel/Version.hpp>
#include <platform/storage/DatabaseServer.hpp>

#include <cstdlib>
#include <exception>
#include <iostream>

int main() {
    std::cout << "Platform server " << platform::kernel::version() << '\n';
    try {
        // Без переменной - PostgreSQL на этой же машине от имени текущего пользователя.
        const char* connectionString = std::getenv("PLATFORM_POSTGRES");
        const auto database = platform::storage::DatabaseServer::create(
            platform::storage::DatabaseEngine::PostgreSql,
            connectionString != nullptr ? connectionString : "");
        std::cout << database->version() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
