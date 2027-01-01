#include <platform/kernel/ModuleEntry.hpp>
#include <platform/passport/FileHash.hpp>
#include <platform/passport/ModuleCatalog.hpp>

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>
#include <utility>

namespace platform::passport {

namespace {

constexpr const char* kPlatformName = "platform";

// "kernel:0123 compiler:gnu-13" по частям.
std::map<std::string, std::string> keyParts(const std::string& key) {
    std::map<std::string, std::string> parts;
    std::istringstream words(key);
    for (std::string word; words >> word;) {
        const std::size_t colon = word.find(':');
        parts[word.substr(0, colon)] = colon == std::string::npos ? "" : word.substr(colon + 1);
    }
    return parts;
}

// Чем ключ модуля отличается от ключа программы. Пусто - ничем.
std::string keyDifference(const std::string& module, const std::string& host) {
    if (module == host) {
        return {};
    }
    std::map<std::string, std::string> own = keyParts(module);
    std::map<std::string, std::string> expected = keyParts(host);
    // Недостающие части - пустыми, чтобы пройти обе стороны разом.
    for (const auto& [name, value] : expected) {
        own.try_emplace(name);
    }
    std::string text;
    for (const auto& [name, value] : own) {
        const std::string& other = expected[name];
        if (value != other) {
            text += (text.empty() ? "" : "; ") + name + " - " + (value.empty() ? "нет" : value) +
                    ", у платформы " + (other.empty() ? "нет" : other);
        }
    }
    return "собран не с этой платформой: " + (text.empty() ? "ключ сборки другой" : text);
}

class Checker {
public:
    Checker(std::vector<CatalogModule> modules, const Host& host)
        : modules_(std::move(modules)), host_(host) {}

    std::vector<CatalogModule> run() {
        for (CatalogModule& module : modules_) {
            if (module.passport) {
                checkItself(module);
                checkVersions(module);
            }
        }
        std::vector<CatalogModule> ordered;
        std::vector<std::string> placed;
        // Модуль встаёт в порядок, когда в нём уже есть всё, от чего он зависит.
        for (bool changed = true; changed;) {
            changed = false;
            for (CatalogModule& module : modules_) {
                if (!module.problems.empty() || contains(placed, module.name)) {
                    continue;
                }
                bool ready = true;
                for (const Requirement& requirement : module.passport->requirements) {
                    const CatalogModule* required = find(requirement.name);
                    if (required != nullptr && !required->problems.empty()) {
                        module.problems.push_back("нужен модуль " + required->name +
                                                  ", а он не подходит");
                        changed = true;
                    }
                    ready = ready && (required == nullptr || contains(placed, required->name));
                }
                if (ready && module.problems.empty()) {
                    placed.push_back(module.name);
                    ordered.push_back(module);
                    changed = true;
                }
            }
        }
        for (CatalogModule& module : modules_) {
            if (contains(placed, module.name)) {
                continue;
            }
            if (module.problems.empty()) {
                module.problems.emplace_back("модули зависят друг от друга по кругу");
            }
            ordered.push_back(std::move(module));
        }
        return ordered;
    }

private:
    static bool contains(const std::vector<std::string>& names, const std::string& name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    }

    // nullptr и для платформы: её версия проверена в checkVersions.
    const CatalogModule* find(const std::string& name) const {
        const auto found =
            std::find_if(modules_.begin(), modules_.end(),
                         [&name](const CatalogModule& module) { return module.name == name; });
        return found == modules_.end() ? nullptr : &*found;
    }

    void checkItself(CatalogModule& module) const {
        const Passport& passport = *module.passport;
        if (passport.name != module.name) {
            module.problems.push_back("в паспорте модуль " + passport.name +
                                      ", каталог должен называться так же");
        }
        checkFile(module, passport.shared, module.problems);
        checkClient(module);
        std::string difference = keyDifference(passport.shared.buildKey, host_.sharedKey);
        if (host_.serverKey) {
            if (passport.server) {
                checkFile(module, *passport.server, module.problems);
                // В ключ серверной части входит и ключ общей: дважды одно и то же не говорится.
                if (difference.empty()) {
                    difference = keyDifference(passport.server->buildKey, *host_.serverKey);
                }
            } else {
                module.problems.emplace_back("нет серверной части");
            }
        }
        if (!difference.empty()) {
            module.problems.push_back(difference);
        }
    }

    void checkClient(CatalogModule& module) const {
        const std::optional<ModuleLibrary>& client = module.passport->client;
        if (!host_.clientKey || !client) {
            return;
        }
        checkFile(module, *client, module.clientProblems);
        if (std::string difference = keyDifference(client->buildKey, *host_.clientKey);
            !difference.empty()) {
            module.clientProblems.push_back(std::move(difference));
        }
    }

    static void checkFile(const CatalogModule& module, const ModuleLibrary& library,
                          std::vector<std::string>& problems) {
        const std::optional<std::string> hash = fileSha256(module.folder / library.file);
        if (!hash) {
            problems.push_back("файл " + library.file + " не прочитан");
        } else if (*hash != library.sha256) {
            problems.push_back("файл " + library.file +
                               " не тот, что в паспорте: повреждён или заменён");
        }
    }

    void checkVersions(CatalogModule& module) const {
        const Passport& passport = *module.passport;
        for (const Requirement& requirement : passport.requirements) {
            if (requirement.name == kPlatformName) {
                if (!requirement.accepts(host_.version)) {
                    module.problems.push_back("нужна " + requirement.toString() +
                                              ", а версия платформы " + host_.version.toString());
                }
                continue;
            }
            const CatalogModule* required = find(requirement.name);
            if (required == nullptr) {
                module.problems.push_back("нужен модуль " + requirement.toString() +
                                          ", а его нет в каталоге");
            } else if (required->passport && !requirement.accepts(required->passport->version)) {
                module.problems.push_back("нужен модуль " + requirement.toString() +
                                          ", а в каталоге версия " +
                                          required->passport->version.toString());
            }
        }
        for (const ModuleHeaders& headers : passport.builtWith) {
            const CatalogModule* used = find(headers.name);
            if (used != nullptr && used->passport && used->passport->headers != headers.hash) {
                module.problems.push_back("собран с другими заголовками модуля " + headers.name +
                                          ": пересоберите его с тем, что в каталоге");
            }
        }
    }

    std::vector<CatalogModule> modules_;
    const Host& host_;
};

CatalogModule readModule(const std::filesystem::path& folder) {
    CatalogModule module{.name = folder.filename().string(), .folder = folder};
    const std::filesystem::path file = folder / kPassportFile;
    std::ifstream text(file);
    if (!text) {
        module.problems.push_back("нет паспорта " + file.string());
        return module;
    }
    try {
        module.passport = parsePassport(text, file.string());
    } catch (const PassportError& error) {
        module.problems.emplace_back(error.what());
    }
    return module;
}

} // namespace

std::vector<CatalogModule> readCatalog(const std::filesystem::path& folder, const Host& host) {
    std::error_code error;
    std::filesystem::directory_iterator entries(folder, error);
    if (error) {
        throw PassportError("Каталог модулей " + folder.string() +
                            " не прочитан: " + error.message());
    }
    std::vector<CatalogModule> modules;
    for (const std::filesystem::directory_entry& entry : entries) {
        if (entry.is_directory()) {
            modules.push_back(readModule(entry.path()));
        }
    }
    // Порядок в каталоге у каждой машины свой, а вывод и порядок загрузки должны повторяться.
    std::sort(modules.begin(), modules.end(),
              [](const CatalogModule& a, const CatalogModule& b) { return a.name < b.name; });
    return Checker(std::move(modules), host).run();
}

kernel::DynamicLibrary openLibrary(const CatalogModule& module, const ModuleLibrary& library) {
    kernel::DynamicLibrary opened(module.folder / library.file);
    const std::string key =
        opened.function<kernel::ModuleBuildKeyFunction>(kernel::kModuleBuildKeyFunction)();
    if (const std::string difference = keyDifference(key, library.buildKey); !difference.empty()) {
        throw PassportError("файл " + library.file + " " + difference);
    }
    return opened;
}

} // namespace platform::passport
