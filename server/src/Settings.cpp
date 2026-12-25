#include "Settings.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <istream>
#include <optional>
#include <regex>
#include <string_view>

namespace platform::server {

namespace {

constexpr const char* kConfigOption = "--config";
constexpr std::string_view kPostgresKey = "postgres";
constexpr std::string_view kPoolSizeKey = "pool_size";
constexpr std::string_view kAddressKey = "address";
constexpr std::string_view kPortKey = "port";
constexpr std::string_view kCertificateKey = "certificate";
constexpr std::string_view kPrivateKeyKey = "key";
constexpr std::string_view kLogKey = "log";
constexpr std::size_t kMaxPoolSize = 100;
constexpr std::size_t kMaxPort = 65535;

std::string_view trim(std::string_view text) {
    constexpr std::string_view kSpaces = " \t\r";
    const std::size_t first = text.find_first_not_of(kSpaces);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

// Целое от 1 до max.
std::optional<std::size_t> parseNumber(std::string_view value, std::size_t max) {
    if (value.empty() || value.size() > 5 ||
        !std::all_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    const auto number = static_cast<std::size_t>(std::stoul(std::string(value)));
    if (number < 1 || number > max) {
        return std::nullopt;
    }
    return number;
}

// Пароль в адресе libpq: "password=..." или "password = ...".
bool hasPassword(const std::string& address) {
    static const std::regex kPassword(R"((^|\s)password\s*=)");
    return std::regex_search(address, kPassword);
}

} // namespace

SettingsFile takeSettingsFile(std::vector<std::string>& arguments) {
    if (arguments.empty() || arguments.front() != kConfigOption) {
        return {};
    }
    if (arguments.size() < 2) {
        throw SettingsError("После --config нужен путь к файлу настроек");
    }
    SettingsFile file{arguments[1], true};
    arguments.erase(arguments.begin(), arguments.begin() + 2);
    return file;
}

Settings parseSettings(std::istream& text, const std::string& path) {
    Settings settings;
    settings.path = path;
    settings.loaded = true;
    std::vector<std::string> keys;
    std::string line;
    for (std::size_t number = 1; std::getline(text, line); ++number) {
        const std::string_view content = trim(line);
        if (content.empty() || content.front() == '#') {
            continue;
        }
        const auto error = [&path, number](const std::string& message) {
            return SettingsError(path + ":" + std::to_string(number) + ": " + message);
        };
        const std::size_t equals = content.find('=');
        if (equals == std::string_view::npos) {
            throw error("нужна строка вида «ключ = значение»");
        }
        const std::string key(trim(content.substr(0, equals)));
        const std::string_view value = trim(content.substr(equals + 1));
        if (key == kPostgresKey) {
            settings.postgres = value;
            if (hasPassword(settings.postgres)) {
                throw error(
                    "пароль PostgreSQL в файл настроек не пишется, храните его в ~/.pgpass");
            }
        } else if (key == kPoolSizeKey) {
            const std::optional<std::size_t> size = parseNumber(value, kMaxPoolSize);
            if (!size) {
                throw error("pool_size - целое число от 1 до " + std::to_string(kMaxPoolSize));
            }
            settings.poolSize = *size;
        } else if (key == kAddressKey) {
            settings.network.address = value;
        } else if (key == kPortKey) {
            const std::optional<std::size_t> port = parseNumber(value, kMaxPort);
            if (!port) {
                throw error("port - целое число от 1 до " + std::to_string(kMaxPort));
            }
            settings.network.port = static_cast<std::uint16_t>(*port);
        } else if (key == kCertificateKey) {
            settings.network.certificate = value;
        } else if (key == kPrivateKeyKey) {
            settings.network.key = value;
        } else if (key == kLogKey) {
            settings.log = value;
        } else {
            throw error("неизвестный ключ \"" + key + "\"");
        }
        if (std::find(keys.begin(), keys.end(), key) != keys.end()) {
            throw error("ключ " + key + " уже задан выше");
        }
        keys.push_back(key);
    }
    if (settings.network.certificate.empty() != settings.network.key.empty()) {
        throw SettingsError(path + ": certificate и key задаются вместе");
    }
    return settings;
}

Settings loadSettings(const SettingsFile& file) {
    if (!file.required && !std::filesystem::exists(file.path)) {
        Settings settings;
        settings.path = file.path;
        return settings;
    }
    std::ifstream text(file.path);
    if (!text) {
        throw SettingsError("Не удалось открыть файл настроек " + file.path);
    }
    return parseSettings(text, file.path);
}

} // namespace platform::server
