#include "postgres/PostgresServer.hpp"
#include <platform/storage/DatabaseServer.hpp>
#include <platform/storage/StorageError.hpp>

namespace platform::storage {

std::unique_ptr<DatabaseServer> DatabaseServer::create(DatabaseEngine engine,
                                                       const std::string& address) {
    switch (engine) {
    case DatabaseEngine::PostgreSql:
        return std::make_unique<postgres::PostgresServer>(address);
    }
    throw StorageError("Неизвестная СУБД");
}

} // namespace platform::storage
