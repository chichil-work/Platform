#include "FormModules.hpp"

#include <platform/client/ClientModules.hpp>
#include <platform/passport/ModuleLoader.hpp>
#include <platform/ui/BuildKey.hpp>

namespace platform::ui {

LoadedForms loadForms(const std::filesystem::path& folder) {
    LoadedForms loaded;
    const auto take = [&loaded](const passport::CatalogModule& module,
                                const kernel::DynamicLibrary& library) {
        const std::string entry = "platform_client_module_" + module.name;
        const ModuleForms* forms = library.function<const ModuleForms*()>(entry.c_str())();
        loaded.forms.push_back({module.name, forms});
    };
    const client::ClientModules modules = client::loadClientModules(
        folder, client::ClientParts{.buildKey = PLATFORM_UI_BUILD_KEY, .take = take});
    for (const passport::ModuleReport& module : modules.catalog.modules) {
        if (!module.problems.empty()) {
            continue;
        }
        for (const std::string& problem : module.clientProblems) {
            loaded.problems.push_back("Модуль " + module.name + ": " + problem);
        }
    }
    return loaded;
}

} // namespace platform::ui
