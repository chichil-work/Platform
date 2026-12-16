#include "CommandLine.hpp"
#include "InfobaseManager.hpp"
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/storage/DatabaseServer.hpp>

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

int main(int argc, char* argv[]) {
    try {
        const std::vector<std::string> arguments(argv + 1, argv + argc);

        // Без переменной - PostgreSQL на этой же машине от имени текущего пользователя.
        const char* address = std::getenv("PLATFORM_POSTGRES");
        auto database = platform::storage::DatabaseServer::create(
            platform::storage::DatabaseEngine::PostgreSql, address != nullptr ? address : "");

        if (arguments.empty()) {
            std::cout << "Platform server " << platform::kernel::version() << '\n'
                      << database->version() << '\n';
        }
        // Модулей пока нет: ни Record, ни шагов миграций.
        platform::server::InfobaseManager manager(std::move(database),
                                                  {platform::kernel::SchemaBuilder().build(), {}});
        return platform::server::runCommand(arguments, manager, std::cout, std::cerr);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
