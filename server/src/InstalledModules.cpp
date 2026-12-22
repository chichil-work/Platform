#include "InstalledModules.hpp"

#include "ModuleEntries.hpp"
#include "PlatformUpdates.hpp"
#include <platform/kernel/Module.hpp>
#include <platform/storage/ModuleEntry.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace platform::server {

namespace {

using ServerModules = std::vector<const storage::ServerModule*>;

std::string nameOf(const storage::ServerModule* module) {
    return module->shared().descriptor().name;
}

// platform и модули, с которыми собран сервер.
ServerModules collectModules() {
    static const PlatformServerModule platformModule{};
    ServerModules modules = {&platformModule};
    for (const storage::ModuleEntry* entry : moduleEntries()) {
        if (entry->abiVersion != storage::kModuleAbiVersion) {
            throw storage::StorageError(
                std::string("Модуль ") + entry->name + " собран с версией ABI " +
                std::to_string(entry->abiVersion) + ", а сервер - с " +
                std::to_string(storage::kModuleAbiVersion) + ": пересоберите модуль");
        }
        modules.push_back(entry->module);
    }
    return orderByDependencies(std::move(modules));
}

const ServerModules& serverModules() {
    static const ServerModules modules = collectModules();
    return modules;
}

std::vector<storage::AuthoredCommit> allDemoData(const kernel::Schema& schema) {
    std::vector<storage::AuthoredCommit> commits;
    for (const storage::ServerModule* module : serverModules()) {
        std::vector<storage::AuthoredCommit> own = module->demoData(schema);
        std::move(own.begin(), own.end(), std::back_inserter(commits));
    }
    return commits;
}

} // namespace

ServerModules orderByDependencies(ServerModules modules) {
    std::set<std::string> known;
    for (const storage::ServerModule* module : modules) {
        known.insert(nameOf(module));
    }
    for (const storage::ServerModule* module : modules) {
        const kernel::ModuleDescriptor descriptor = module->shared().descriptor();
        for (const std::string& dependency : descriptor.dependencies) {
            if (known.count(dependency) == 0) {
                throw storage::StorageError("Модуль " + nameOf(module) + " зависит от модуля " +
                                            dependency + ", которого нет на сервере");
            }
        }
    }

    ServerModules ordered;
    ordered.reserve(modules.size());
    std::set<std::string> placed;
    while (!modules.empty()) {
        const auto ready = std::find_if(
            modules.begin(), modules.end(), [&placed](const storage::ServerModule* module) {
                const std::vector<std::string> dependencies =
                    module->shared().descriptor().dependencies;
                return std::all_of(dependencies.begin(), dependencies.end(),
                                   [&placed](const std::string& dependency) {
                                       return placed.count(dependency) != 0;
                                   });
            });
        if (ready == modules.end()) {
            std::string names;
            for (const storage::ServerModule* module : modules) {
                names += (names.empty() ? "" : ", ") + nameOf(module);
            }
            throw storage::StorageError("Модули зависят друг от друга по кругу: " + names);
        }
        placed.insert(nameOf(*ready));
        ordered.push_back(*ready);
        modules.erase(ready);
    }
    return ordered;
}

Configuration installedModules() {
    std::vector<const kernel::Module*> shared;
    std::vector<storage::ModuleUpdates> updates;
    updates.reserve(serverModules().size());
    for (const storage::ServerModule* module : serverModules()) {
        const std::string name = nameOf(module);
        shared.push_back(&module->shared());
        updates.push_back(module->updates());
        if (updates.back().module != name) {
            throw storage::StorageError("Модуль " + name + ": обновления другого модуля " +
                                        updates.back().module);
        }
    }
    return {.schema = kernel::buildSchema(shared),
            .modules = std::move(updates),
            .demoData = allDemoData};
}

} // namespace platform::server
