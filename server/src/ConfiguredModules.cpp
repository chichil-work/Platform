#include "ConfiguredModules.hpp"

#include "Settings.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/passport/KeyValueText.hpp>

#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <memory>
#include <string_view>
#include <system_error>
#include <utility>

namespace platform::server {

namespace {

using passport::KeyValue;

constexpr std::string_view kModulesKey = "modules";

bool contains(const std::vector<std::string>& names, const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

std::string nameOf(const storage::ServerModule& module) {
    return module.shared().descriptor().name;
}

std::vector<std::string> readInfobaseModules(const std::string& path) {
    std::ifstream text(path);
    if (!text) {
        throw SettingsError("Не удалось открыть файл настроек базы " + path);
    }
    return parseInfobaseModules(text, path);
}

} // namespace

std::vector<std::string> parseInfobaseModules(std::istream& text, const std::string& path) {
    std::vector<KeyValue> items;
    try {
        items = passport::parseKeyValues(text, path);
    } catch (const passport::KeyValueError& error) {
        throw SettingsError(error.what());
    }
    std::vector<std::string> names;
    for (const KeyValue& item : items) {
        const auto error = [&path, &item](const std::string& message) {
            return SettingsError(passport::errorAt(path, item, message));
        };
        if (item.key != kModulesKey) {
            throw error("неизвестный ключ \"" + item.key + "\"");
        }
        std::string_view rest = item.value;
        while (!rest.empty()) {
            const std::size_t comma = rest.find(',');
            std::string name(passport::trim(rest.substr(0, comma)));
            rest = comma == std::string_view::npos ? std::string_view() : rest.substr(comma + 1);
            if (name == kernel::kPlatformModuleName) {
                throw error("модуль platform есть в каждой базе, его не указывают");
            }
            if (!kernel::isValidModuleName(name)) {
                throw error("неверное имя модуля \"" + name +
                            "\": имена перечисляют через запятую");
            }
            if (contains(names, name)) {
                throw error("модуль " + name + " указан дважды");
            }
            names.push_back(std::move(name));
        }
    }
    if (items.empty()) {
        throw SettingsError(path + ": нет строки «modules = …»");
    }
    return names;
}

ConfiguredModules::ConfiguredModules(std::filesystem::path folder, InstalledModules installed)
    : folder_(std::move(folder)), installed_(std::move(installed)) {}

ModuleSet ConfiguredModules::select(const std::string& infobase,
                                    const std::vector<std::string>& stored) const {
    ModuleSet set;
    set.file = (folder_ / (infobase + ".conf")).string();
    try {
        std::vector<std::string> names;
        std::error_code failure;
        const bool exists = std::filesystem::exists(set.file, failure);
        if (failure) {
            throw SettingsError("Не удалось открыть файл настроек базы " + set.file + ": " +
                                failure.message());
        }
        if (exists) {
            names = readInfobaseModules(set.file);
        } else if (stored.empty()) {
            set.problems.push_back("Нет файла настроек базы " + set.file +
                                   ". Создайте его и повторите команду. Образец со всеми "
                                   "модулями сервера, лишние уберите:\n\n" +
                                   sample());
            return set;
        } else {
            set.fromInfobase = true;
            std::copy_if(
                stored.begin(), stored.end(), std::back_inserter(names),
                [](const std::string& name) { return name != kernel::kPlatformModuleName; });
        }
        set.problems = problemsOf(names, set.fromInfobase ? "базе" : set.file);
        if (!set.problems.empty()) {
            return set;
        }
        // Порядок сервера: зависимости раньше зависящих.
        std::vector<const storage::ServerModule*> selected;
        std::copy_if(installed_.modules.begin(), installed_.modules.end(),
                     std::back_inserter(selected), [&names](const storage::ServerModule* module) {
                         const std::string name = nameOf(*module);
                         return name == kernel::kPlatformModuleName || contains(names, name);
                     });
        set.configuration = std::make_shared<const Configuration>(configurationOf(selected));
    } catch (const std::exception& error) {
        set.problems.emplace_back(error.what());
    }
    return set;
}

std::optional<int> ConfiguredModules::version(const std::string& module) const {
    for (const storage::ServerModule* installed : installed_.modules) {
        if (nameOf(*installed) == module) {
            return installed->updates().version;
        }
    }
    return std::nullopt;
}

std::vector<std::string> ConfiguredModules::problemsOf(const std::vector<std::string>& names,
                                                       const std::string& source) const {
    std::vector<std::string> problems;
    for (const std::string& name : names) {
        const auto module =
            std::find_if(installed_.modules.begin(), installed_.modules.end(),
                         [&name](const auto* item) { return nameOf(*item) == name; });
        if (module == installed_.modules.end()) {
            const auto report =
                std::find_if(installed_.reports.begin(), installed_.reports.end(),
                             [&name](const ModuleReport& item) { return item.name == name; });
            problems.push_back(report == installed_.reports.end() || report->problems.empty()
                                   ? "модуля " + name + " нет на сервере"
                                   : "модуль " + name +
                                         " не загружен: " + report->problems.front());
            continue;
        }
        for (const std::string& dependency : (*module)->shared().descriptor().dependencies) {
            if (dependency != kernel::kPlatformModuleName && !contains(names, dependency)) {
                problems.push_back("модулю " + name + " нужен модуль " + dependency +
                                   ", а его нет в " + source);
            }
        }
    }
    return problems;
}

std::string ConfiguredModules::sample() const {
    std::string names;
    for (const storage::ServerModule* module : installed_.modules) {
        if (const std::string name = nameOf(*module); name != kernel::kPlatformModuleName) {
            names += (names.empty() ? "" : ", ") + name;
        }
    }
    return "# Модули базы через запятую. Модуль platform есть всегда, его не указывают.\n"
           "modules = " +
           names;
}

} // namespace platform::server
