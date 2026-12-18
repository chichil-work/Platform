#include "InstalledModules.hpp"

#include "PlatformUpdates.hpp"
#include <platform/kernel/Module.hpp>
#include <platform/storage/ServerModule.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/trade/TradeServerModule.hpp>

#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace platform::server {

namespace {

using ServerModules = std::vector<const storage::ServerModule*>;

// Модули, с которыми собран сервер: зависимости раньше зависящих.
const ServerModules& serverModules() {
    static const PlatformServerModule platformModule{};
    static const trade::TradeServerModule tradeModule{};
    static const ServerModules modules = {&platformModule, &tradeModule};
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
        const std::string name = module->shared().descriptor().name;
        shared.push_back(&module->shared());
        updates.push_back(module->updates());
        if (updates.back().module != name) {
            throw storage::StorageError("Модуль " + name + ": обновления другого модуля " +
                                        updates.back().module);
        }
    }
    return {kernel::buildSchema(shared), std::move(updates), allDemoData};
}

} // namespace platform::server
