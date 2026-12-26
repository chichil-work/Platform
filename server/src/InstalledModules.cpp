#include "InstalledModules.hpp"

#include "PlatformUpdates.hpp"
#include <platform/kernel/Module.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/passport/ModuleCatalog.hpp>
#include <platform/storage/ModuleEntry.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <exception>
#include <iterator>
#include <string_view>
#include <utility>

namespace platform::server {

namespace {

using passport::CatalogModule;
using passport::Requirement;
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

// Обе библиотеки модуля и его объект. Общая - первой: серверная скомпонована с ней и получит ту,
// что проверена и уже загружена.
const storage::ServerModule* load(const CatalogModule& module) {
    const kernel::DynamicLibrary shared =
        passport::openLibrary(module, module.passport.value().shared);
    const kernel::DynamicLibrary server =
        passport::openLibrary(module, module.passport.value().server.value());
    const std::string sharedEntry = "platform_shared_module_" + module.name;
    const std::string serverEntry = "platform_server_module_" + module.name;
    // Нужна клиенту, поэтому её отсутствие видно уже здесь.
    shared.function<const kernel::Module*()>(sharedEntry.c_str());
    return server.function<const storage::ServerModule*()>(serverEntry.c_str())();
}

// То, что модуль говорит о себе кодом, должно совпадать с паспортом. StorageError, если нет.
void checkDescription(const storage::ServerModule& module, const CatalogModule& found) {
    const kernel::ModuleDescriptor descriptor = module.shared().descriptor();
    if (descriptor.name != found.name) {
        throw storage::StorageError("в коде модуль называется " + descriptor.name);
    }
    const std::vector<Requirement>& requirements = found.passport.value().requirements;
    for (const std::string& dependency : descriptor.dependencies) {
        if (std::none_of(
                requirements.begin(), requirements.end(),
                [&dependency](const Requirement& item) { return item.name == dependency; })) {
            throw storage::StorageError("зависит от модуля " + dependency +
                                        ", а в паспорте этого нет: добавьте его в REQUIRES");
        }
    }
    if (const std::string updated = module.updates().module; updated != found.name) {
        throw storage::StorageError("обновления другого модуля: " + updated);
    }
}

// Добавляет модуль, если с ним получается схема. Возвращает, почему не добавил; пусто - добавил.
std::string add(const CatalogModule& found, ServerModules& modules,
                std::vector<ModuleReport>& reports) {
    for (const Requirement& requirement : found.passport.value().requirements) {
        const auto required =
            std::find_if(reports.begin(), reports.end(), [&requirement](const ModuleReport& item) {
                return item.name == requirement.name && !item.problems.empty();
            });
        if (required != reports.end()) {
            return "нужен модуль " + required->name + ", а он не загружен";
        }
    }
    try {
        const storage::ServerModule* module = load(found);
        checkDescription(*module, found);
        ServerModules extended = modules;
        extended.push_back(module);
        schemaOf(extended);
        modules = std::move(extended);
        return {};
    } catch (const std::exception& error) {
        return error.what();
    }
}

} // namespace

std::filesystem::path defaultModulesFolder() {
    const std::filesystem::path program = std::filesystem::read_symlink("/proc/self/exe");
    return program.parent_path().parent_path() / "lib" / "modules";
}

InstalledModules loadInstalledModules(const std::filesystem::path& folder) {
    static const PlatformServerModule platformModule{};
    ServerModules modules = {&platformModule};
    std::vector<ModuleReport> reports;
    std::string catalogError;
    std::vector<CatalogModule> catalog;
    try {
        catalog = passport::readCatalog(folder, thisServer());
    } catch (const passport::PassportError& error) {
        catalogError = error.what();
    }
    for (const CatalogModule& found : catalog) {
        ModuleReport report{.name = found.name, .problems = found.problems};
        if (found.passport) {
            report.version = found.passport->version.toString();
        }
        if (report.problems.empty()) {
            if (std::string problem = add(found, modules, reports); !problem.empty()) {
                report.problems.push_back(std::move(problem));
            }
        }
        reports.push_back(std::move(report));
    }

    return {.folder = folder,
            .error = std::move(catalogError),
            .reports = std::move(reports),
            .modules = std::move(modules)};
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
    return {.schema = schemaOf(modules), .modules = std::move(updates), .demoData = demoData};
}

} // namespace platform::server
