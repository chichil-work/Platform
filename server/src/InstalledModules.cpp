#include "InstalledModules.hpp"

#include "ModuleEntries.hpp"
#include "PlatformUpdates.hpp"
#include <platform/kernel/Module.hpp>
#include <platform/storage/ModuleEntry.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace platform::server {

namespace {

using ServerModules = std::vector<const storage::ServerModule*>;

std::string nameOf(const storage::ServerModule* module) {
    return module->shared().descriptor().name;
}

// Зависимости раньше зависящих, в остальном - в прежнем порядке.
ServerModules orderByDependencies(const ServerModules& modules) {
    std::vector<kernel::ModuleDescriptor> descriptors;
    descriptors.reserve(modules.size());
    for (const storage::ServerModule* module : modules) {
        descriptors.push_back(module->shared().descriptor());
    }
    ServerModules ordered;
    ordered.reserve(modules.size());
    for (const std::size_t index : kernel::dependencyOrder(descriptors)) {
        ordered.push_back(modules[index]);
    }
    return ordered;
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
    return orderByDependencies(modules);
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
