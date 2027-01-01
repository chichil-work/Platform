#include "ProgramFile.hpp"
#include <platform/passport/ModuleLoader.hpp>

#include <algorithm>
#include <exception>
#include <utility>

namespace platform::passport {

namespace {

const kernel::Module& loadShared(const CatalogModule& found) {
    const kernel::DynamicLibrary library = openLibrary(found, found.passport.value().shared);
    const std::string entry = "platform_shared_module_" + found.name;
    return *library.function<const kernel::Module*()>(entry.c_str())();
}

// То, что модуль говорит о себе кодом, должно совпадать с паспортом. PassportError, если нет.
void checkDescription(const kernel::Module& module, const CatalogModule& found) {
    const kernel::ModuleDescriptor descriptor = module.descriptor();
    if (descriptor.name != found.name) {
        throw PassportError("в коде модуль называется " + descriptor.name);
    }
    const std::vector<Requirement>& requirements = found.passport.value().requirements;
    for (const std::string& dependency : descriptor.dependencies) {
        if (std::none_of(
                requirements.begin(), requirements.end(),
                [&dependency](const Requirement& item) { return item.name == dependency; })) {
            throw PassportError("зависит от модуля " + dependency +
                                ", а в паспорте этого нет: добавьте его в REQUIRES");
        }
    }
}

// Возвращает, почему модуль не загружен. Пусто - загружен.
std::string load(const CatalogModule& found, const CatalogReport& loaded, const TakeModule& take) {
    for (const Requirement& requirement : found.passport.value().requirements) {
        const ModuleReport* required = loaded.find(requirement.name);
        if (required != nullptr && !required->problems.empty()) {
            return "нужен модуль " + required->name + ", а он не загружен";
        }
    }
    try {
        const kernel::Module& shared = loadShared(found);
        checkDescription(shared, found);
        take(found, shared);
        return {};
    } catch (const std::exception& error) {
        return error.what();
    }
}

// Возвращает, почему клиентская часть не загружена. Пусто - загружена.
std::string loadClient(const CatalogModule& found, const TakeClientPart& take) {
    try {
        take(found, openLibrary(found, found.passport.value().client.value()));
        return {};
    } catch (const std::exception& error) {
        return error.what();
    }
}

} // namespace

const ModuleReport* CatalogReport::find(const std::string& name) const {
    const auto found =
        std::find_if(modules.begin(), modules.end(),
                     [&name](const ModuleReport& module) { return module.name == name; });
    return found == modules.end() ? nullptr : &*found;
}

std::filesystem::path programRoot() {
    return programFile().parent_path().parent_path();
}

std::filesystem::path defaultModulesFolder() {
    return programRoot() / "lib" / "modules";
}

CatalogReport loadCatalog(const std::filesystem::path& folder, const Host& host,
                          const TakeModule& take, const TakeClientPart& takeClient) {
    CatalogReport report{.folder = folder};
    std::vector<CatalogModule> catalog;
    try {
        catalog = readCatalog(folder, host);
    } catch (const PassportError& error) {
        report.error = error.what();
    }
    for (const CatalogModule& found : catalog) {
        ModuleReport module{
            .name = found.name, .problems = found.problems, .clientProblems = found.clientProblems};
        if (found.passport) {
            module.version = found.passport->version.toString();
        }
        if (module.problems.empty()) {
            if (std::string problem = load(found, report, take); !problem.empty()) {
                module.problems.push_back(std::move(problem));
            }
        }
        if (takeClient && module.problems.empty() && module.clientProblems.empty() &&
            host.clientKey && found.passport.value().client) {
            if (std::string problem = loadClient(found, takeClient); !problem.empty()) {
                module.clientProblems.push_back(std::move(problem));
            }
        }
        report.modules.push_back(std::move(module));
    }
    return report;
}

} // namespace platform::passport
