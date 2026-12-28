#include "InstalledModules.hpp"

#include "PlatformServerModule.hpp"
#include <platform/kernel/Module.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/storage/ModuleEntry.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace platform::server {

namespace {

using passport::CatalogModule;
using ServerModules = std::vector<const storage::ServerModule*>;

passport::Host thisServer() {
    return {.version = passport::Version::parse(kernel::version()).value(),
            .sharedKey = PLATFORM_KERNEL_BUILD_KEY,
            .serverKey = PLATFORM_STORAGE_BUILD_KEY};
}

kernel::Schema schemaOf(const ServerModules& modules) {
    std::vector<const kernel::Module*> shared;
    shared.reserve(modules.size());
    for (const storage::ServerModule* module : modules) {
        shared.push_back(&module->shared());
    }
    return kernel::buildSchema(shared);
}

// Серверная часть модуля. Общая уже загружена: серверная скомпонована с ней и получит её же.
const storage::ServerModule* loadServer(const CatalogModule& found) {
    const kernel::DynamicLibrary library =
        passport::openLibrary(found, found.passport.value().server.value());
    const std::string entry = "platform_server_module_" + found.name;
    const auto* module = library.function<const storage::ServerModule*()>(entry.c_str())();
    if (const std::string updated = module->updates().module; updated != found.name) {
        throw storage::StorageError("обновления другого модуля: " + updated);
    }
    return module;
}

} // namespace

InstalledModules loadInstalledModules(const std::filesystem::path& folder) {
    static const PlatformServerModule platformModule{};
    ServerModules modules = {&platformModule};
    const auto take = [&modules](const CatalogModule& found, const kernel::Module&) {
        ServerModules extended = modules;
        extended.push_back(loadServer(found));
        // Схема с ним получается, иначе исключение.
        schemaOf(extended);
        modules = std::move(extended);
    };
    passport::CatalogReport catalog = passport::loadCatalog(folder, thisServer(), take);
    return {.catalog = std::move(catalog), .modules = std::move(modules)};
}

Configuration configurationOf(const std::vector<const storage::ServerModule*>& modules) {
    std::vector<storage::ModuleUpdates> updates;
    updates.reserve(modules.size());
    for (const storage::ServerModule* module : modules) {
        updates.push_back(module->updates());
    }
    const auto demoData = [modules](const kernel::Schema& schema) {
        std::vector<storage::AuthoredCommit> commits;
        for (const storage::ServerModule* module : modules) {
            std::vector<storage::AuthoredCommit> own = module->demoData(schema);
            std::move(own.begin(), own.end(), std::back_inserter(commits));
        }
        return commits;
    };
    return {.schema = schemaOf(modules),
            .modules = std::move(updates),
            .demoData = demoData,
            .handlers = modules};
}

} // namespace platform::server
