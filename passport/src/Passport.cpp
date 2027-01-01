#include <platform/passport/KeyValueText.hpp>
#include <platform/passport/Passport.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <functional>
#include <system_error>
#include <utility>

namespace platform::passport {

namespace {

constexpr std::string_view kFormat = "1";

std::vector<std::string> split(std::string_view text, char separator) {
    std::vector<std::string> parts;
    while (!text.empty()) {
        const std::size_t end = std::min(text.find(separator), text.size());
        if (const std::string_view part = trim(text.substr(0, end)); !part.empty()) {
            parts.emplace_back(part);
        }
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return parts;
}

// "trade >=2 <3". nullopt - написано иначе.
std::optional<Requirement> parseRequirement(const std::string& text) {
    const std::vector<std::string> words = split(text, ' ');
    if (words.empty()) {
        return std::nullopt;
    }
    Requirement requirement{.name = words.front()};
    for (std::size_t i = 1; i < words.size(); ++i) {
        const bool from = words[i].starts_with(">=");
        std::optional<Version>& bound = from ? requirement.from : requirement.before;
        if ((!from && !words[i].starts_with('<')) || bound) {
            return std::nullopt;
        }
        bound = Version::parse(std::string_view(words[i]).substr(from ? 2 : 1));
        if (!bound) {
            return std::nullopt;
        }
    }
    return requirement;
}

// "trade:0123456789abcdef".
std::optional<ModuleHeaders> parseHeaders(const std::string& text) {
    const std::size_t colon = text.find(':');
    if (colon == std::string::npos) {
        return std::nullopt;
    }
    return ModuleHeaders{text.substr(0, colon), text.substr(colon + 1)};
}

// Библиотека лежит в каталоге модуля: путь в другое место - ошибка.
bool isFileName(std::string_view text) {
    return text.find_first_of("/\\:") == std::string_view::npos && text != "." && text != "..";
}

class Reader {
public:
    Reader(std::vector<KeyValue> items, const std::string& path)
        : items_(std::move(items)), path_(path) {}

    // nullopt - такого ключа нет.
    std::optional<KeyValue> take(std::string_view key) {
        const auto found = std::find_if(items_.begin(), items_.end(),
                                        [key](const KeyValue& item) { return item.key == key; });
        if (found == items_.end()) {
            return std::nullopt;
        }
        KeyValue item = std::move(*found);
        items_.erase(found);
        return item;
    }

    std::string require(std::string_view key) {
        std::optional<KeyValue> item = take(key);
        if (!item || item->value.empty()) {
            throw PassportError(path_ + ": нет ключа " + std::string(key));
        }
        return std::move(item->value);
    }

    // Список через запятую. parse отдаёт nullopt, если элемент написан неверно.
    template <typename Item>
    std::vector<Item> list(std::string_view key,
                           const std::function<std::optional<Item>(const std::string&)>& parse) {
        std::vector<Item> result;
        const std::optional<KeyValue> item = take(key);
        if (!item) {
            return result;
        }
        for (const std::string& part : split(item->value, ',')) {
            std::optional<Item> parsed = parse(part);
            if (!parsed) {
                throw PassportError(errorAt(path_, *item, "непонятно «" + part + "»"));
            }
            result.push_back(std::move(*parsed));
        }
        return result;
    }

    // prefix - shared или server.
    ModuleLibrary library(const std::string& prefix) {
        ModuleLibrary library{.file = require(prefix + "_library"),
                              .sha256 = require(prefix + "_sha256"),
                              .buildKey = require(prefix + "_key")};
        if (!isFileName(library.file)) {
            throw PassportError(path_ + ": " + prefix + "_library - имя файла без каталога");
        }
        return library;
    }

    bool has(std::string_view key) const {
        return std::any_of(items_.begin(), items_.end(),
                           [key](const KeyValue& item) { return item.key == key; });
    }

    void finish() const {
        if (!items_.empty()) {
            throw PassportError(
                errorAt(path_, items_.front(), "неизвестный ключ \"" + items_.front().key + "\""));
        }
    }

private:
    std::vector<KeyValue> items_;
    const std::string path_;
};

std::vector<KeyValue> readItems(std::istream& text, const std::string& path) {
    try {
        return parseKeyValues(text, path);
    } catch (const KeyValueError& error) {
        throw PassportError(error.what());
    }
}

} // namespace

std::optional<Version> Version::parse(std::string_view text) {
    Version version;
    const char* position = text.data();
    const char* const end = position + text.size();
    for (std::size_t i = 0; i < version.parts.size(); ++i) {
        const auto [next, error] = std::from_chars(position, end, version.parts.at(i));
        if (error != std::errc()) {
            return std::nullopt;
        }
        if (next == end) {
            return version;
        }
        if (*next != '.') {
            return std::nullopt;
        }
        position = next + 1;
    }
    return std::nullopt;
}

std::string Version::toString() const {
    return std::to_string(parts[0]) + '.' + std::to_string(parts[1]) + '.' +
           std::to_string(parts[2]);
}

bool Requirement::accepts(const Version& version) const {
    return (!from || version >= *from) && (!before || version < *before);
}

std::string Requirement::toString() const {
    return name + (from ? " >=" + from->toString() : "") +
           (before ? " <" + before->toString() : "");
}

Passport parsePassport(std::istream& text, const std::string& path) {
    Reader reader(readItems(text, path), path);
    // Первым: в другом формате и остальные ключи могут быть другими.
    if (const std::string format = reader.require("format"); format != kFormat) {
        throw PassportError(path + ": формат паспорта " + format + ", а платформа понимает " +
                            std::string(kFormat));
    }
    Passport passport;
    passport.name = reader.require("name");
    const std::string version = reader.require("version");
    const std::optional<Version> parsed = Version::parse(version);
    if (!parsed) {
        throw PassportError(path + ": неверная версия " + version);
    }
    passport.version = *parsed;
    passport.requirements = reader.list<Requirement>("requires", parseRequirement);
    passport.headers = reader.require("headers");
    passport.builtWith = reader.list<ModuleHeaders>("built_with", parseHeaders);
    passport.provides = reader.list<std::string>(
        "provides", [](const std::string& name) { return std::optional<std::string>(name); });
    passport.shared = reader.library("shared");
    if (reader.has("server_library") || reader.has("server_key")) {
        passport.server = reader.library("server");
    }
    if (reader.has("client_library") || reader.has("client_key")) {
        passport.client = reader.library("client");
    }
    reader.finish();
    return passport;
}

} // namespace platform::passport
