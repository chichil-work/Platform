#include "Delivery.hpp"

#include <platform/kernel/Version.hpp>
#include <platform/passport/FileHash.hpp>
#include <platform/passport/KeyValueText.hpp>
#include <platform/passport/ModuleCatalog.hpp>

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

namespace platform::server {

namespace {

namespace fs = std::filesystem;

constexpr const char* kSums = "SHA256SUMS";
constexpr std::string_view kClients = "clients/";
constexpr const char* kPlatformFile = "platform.txt";
constexpr const char* kModules = "lib/modules/";
constexpr std::size_t kHashDigits = 64;
// Сколько цифр хеша видно в версии поставки.
constexpr std::size_t kShownDigits = 8;

// Файлы по пути от корня. Хеш - шестнадцатеричными цифрами.
using Sums = std::map<std::string, std::string>;

// Путь остаётся внутри каталога, от которого отсчитан.
bool isInside(const std::string& path) {
    const fs::path parsed(path);
    return !path.empty() && parsed.is_relative() &&
           std::none_of(parsed.begin(), parsed.end(),
                        [](const fs::path& part) { return part == ".." || part == "."; });
}

// Обычный файл, а не ссылка: ссылка могла бы увести за пределы поставки.
bool isPlainFile(const fs::path& path) {
    std::error_code error;
    return fs::symlink_status(path, error).type() == fs::file_type::regular;
}

std::string sumsHash(const Sums& sums) {
    std::string text;
    for (const auto& [path, hash] : sums) {
        text.append(hash).append("  ").append(path).append("\n");
    }
    return passport::textSha256(text);
}

std::string versionText(const std::string& hash) {
    return std::string(kernel::version()) + "-" + hash.substr(0, kShownDigits);
}

class Reader {
public:
    Reader(const fs::path& folder, const InstalledModules& installed)
        : installed_(installed), delivery_{.folder = folder} {}

    Delivery read() {
        std::error_code error;
        if (!fs::exists(delivery_.folder / kSums, error)) {
            if (fs::exists(delivery_.folder / kClients, error)) {
                fail(std::string("нет файла ") + kSums);
            }
            return std::move(delivery_);
        }
        readSums();
        for (const auto& [path, hash] : sums_) {
            checkFile(path, hash);
        }
        if (delivery_.problems.empty()) {
            // Дальше к файлам платформы добавляются модули.
            const Sums platform = sums_;
            addServerModules();
            for (const auto& [path, hash] : platform) {
                if (const std::string target = targetOf(path);
                    !target.empty() && path == clientFolder(target) + kPlatformFile) {
                    addClient(target, platform);
                }
            }
            if (delivery_.clients.empty()) {
                fail("нет ни одного клиента");
            }
        }
        if (delivery_.problems.empty()) {
            delivery_.version = versionText(sumsHash(sums_));
        } else {
            delivery_.clients.clear();
            delivery_.files.clear();
        }
        return std::move(delivery_);
    }

private:
    void fail(std::string problem) { delivery_.problems.push_back(std::move(problem)); }

    static std::string clientFolder(const std::string& target) {
        return std::string(kClients) + target + "/";
    }

    // "linux-x86_64" для "clients/linux-x86_64/bin/platform_client". Пусто - файл сервера.
    static std::string targetOf(const std::string& path) {
        if (path.rfind(kClients, 0) != 0) {
            return {};
        }
        const std::size_t end = path.find('/', kClients.size());
        return end == std::string::npos ? std::string()
                                        : path.substr(kClients.size(), end - kClients.size());
    }

    // Строки sha256sum: 64 цифры, два пробела или пробел со звёздочкой, путь.
    void readSums() {
        std::ifstream file(delivery_.folder / kSums, std::ios::binary);
        for (std::string line; std::getline(file, line);) {
            const std::size_t digits = line.find_first_not_of("0123456789abcdef");
            if (digits != kHashDigits || line.size() < kHashDigits + 3 ||
                !isInside(line.substr(kHashDigits + 2))) {
                fail(std::string(kSums) + ": непонятная строка \"" + line + "\"");
                return;
            }
            sums_[line.substr(kHashDigits + 2)] = line.substr(0, kHashDigits);
        }
        if (sums_.empty()) {
            fail(std::string(kSums) + " пуст или не прочитан");
        }
    }

    void checkFile(const std::string& path, const std::string& expected) {
        const fs::path file = delivery_.folder / path;
        if (!isPlainFile(file)) {
            fail("нет файла " + path);
            return;
        }
        const std::optional<std::string> hash = passport::fileSha256(file);
        if (!hash) {
            fail("файл " + path + " не прочитан");
        } else if (*hash != expected) {
            fail("файл " + path + " испорчен или заменён");
        }
    }

    // Модули сервера уже сверены с паспортами. Здесь они нужны только версии поставки.
    void addServerModules() {
        for (const passport::ModuleReport& module : installed_.catalog.modules) {
            if (!module.problems.empty()) {
                continue;
            }
            for (const auto& entry :
                 fs::directory_iterator(installed_.catalog.folder / module.name)) {
                if (const std::optional<std::string> hash = passport::fileSha256(entry.path())) {
                    sums_[kModules + module.name + "/" + entry.path().filename().string()] = *hash;
                }
            }
        }
    }

    void addClient(const std::string& target, const Sums& platform) {
        const std::string prefix = clientFolder(target);
        const fs::path root = delivery_.folder / prefix;
        const std::optional<passport::Host> host = readHost(root / kPlatformFile, prefix);
        if (!host) {
            return;
        }
        Sums files;
        for (const auto& [path, hash] : platform) {
            if (path.rfind(prefix, 0) == 0) {
                files[path.substr(prefix.size())] = hash;
            }
        }
        addClientModules(target, root, *host, files);

        DeliveredClient client{.target = target, .hash = sumsHash(files)};
        client.version = versionText(client.hash);
        for (const auto& [path, hash] : files) {
            std::error_code error;
            const std::uintmax_t size = fs::file_size(root / path, error);
            if (error) {
                fail("файл " + prefix + path + " не прочитан");
                return;
            }
            client.files.push_back({path, size, hash});
            delivery_.files[passport::fromHex(hash)] = root / path;
            sums_[prefix + path] = hash;
        }
        delivery_.clients.push_back(std::move(client));
    }

    // Версия и ключ сборки клиента: с ними сверяются его модули. nullopt - причина в problems.
    std::optional<passport::Host> readHost(const fs::path& file, const std::string& prefix) {
        std::ifstream text(file);
        std::string version;
        std::string key;
        try {
            for (const passport::KeyValue& item : passport::parseKeyValues(text, file.string())) {
                if (item.key == "version") {
                    version = item.value;
                } else if (item.key == "key") {
                    key = item.value;
                }
            }
        } catch (const passport::KeyValueError& error) {
            fail(error.what());
            return std::nullopt;
        }
        const std::optional<passport::Version> parsed = passport::Version::parse(version);
        if (!parsed || version != kernel::version()) {
            fail("в " + prefix + " клиент версии " + version + ", а сервер - " +
                 std::string(kernel::version()));
            return std::nullopt;
        }
        return passport::Host{.version = *parsed, .sharedKey = key};
    }

    // Серверной части среди файлов клиента нет, даже если она лежит в каталоге его модуля.
    void addClientModules(const std::string& target, const fs::path& root,
                          const passport::Host& host, Sums& files) {
        std::vector<passport::CatalogModule> catalog;
        if (std::error_code error; fs::exists(root / kModules, error)) {
            catalog = passport::readCatalog(root / kModules, host);
        }
        const auto warn = [&](const std::string& module, const std::string& problem) {
            delivery_.warnings.push_back("клиент " + target + ", модуль " + module + ": " +
                                         problem);
        };
        std::map<std::string, std::string> versions;
        for (const passport::CatalogModule& module : catalog) {
            for (const std::string& problem : module.problems) {
                warn(module.name, problem);
            }
            if (!module.problems.empty() || !module.passport) {
                versions[module.name] = {};
                continue;
            }
            const std::string library = module.passport->shared.file;
            const std::optional<std::string> passportHash =
                passport::fileSha256(module.folder / passport::kPassportFile);
            if (!passportHash || !isPlainFile(module.folder / library) ||
                !isPlainFile(module.folder / passport::kPassportFile)) {
                warn(module.name, "в его каталоге не обычные файлы");
                versions[module.name] = {};
                continue;
            }
            const std::string folder = kModules + module.name + "/";
            files[folder + passport::kPassportFile] = *passportHash;
            files[folder + library] = module.passport->shared.sha256;
            versions[module.name] = module.passport->version.toString();
        }
        for (const passport::ModuleReport& module : installed_.catalog.modules) {
            if (!module.problems.empty()) {
                continue;
            }
            const auto found = versions.find(module.name);
            if (found == versions.end()) {
                warn(module.name, "его нет, а у сервера есть");
            } else if (!found->second.empty() && found->second != module.version) {
                warn(module.name, "версия " + found->second + ", а у сервера " + module.version);
            }
        }
    }

    const InstalledModules& installed_;
    Delivery delivery_;
    // Файлы платформы из SHA256SUMS, потом и файлы модулей.
    Sums sums_;
};

} // namespace

const DeliveredClient* Delivery::find(const std::string& target) const {
    const auto found =
        std::find_if(clients.begin(), clients.end(),
                     [&target](const DeliveredClient& client) { return client.target == target; });
    return found == clients.end() ? nullptr : &*found;
}

Delivery readDelivery(const std::filesystem::path& folder, const InstalledModules& installed) {
    return Reader(folder, installed).read();
}

} // namespace platform::server
