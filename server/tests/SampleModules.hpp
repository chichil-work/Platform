#pragma once

#include "InstalledModules.hpp"

#include <vector>

namespace platform::server::test {

// Модуль sample, загруженный как настоящий: единица (sample_unit), товар со ссылкой на неё
// (sample_product) и заметка (sample_note).
inline const InstalledModules& sampleModules() {
    static const InstalledModules installed = loadInstalledModules(PLATFORM_TEST_MODULES);
    return installed;
}

// Его общая часть - для клиента.
inline std::vector<const kernel::Module*> sampleClientModules() {
    std::vector<const kernel::Module*> modules;
    for (const storage::ServerModule* module : sampleModules().modules) {
        if (module->shared().descriptor().name != "platform") {
            modules.push_back(&module->shared());
        }
    }
    return modules;
}

} // namespace platform::server::test
