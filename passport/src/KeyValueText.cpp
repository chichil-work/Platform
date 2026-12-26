#include <platform/passport/KeyValueText.hpp>

#include <algorithm>

namespace platform::passport {

std::vector<KeyValue> parseKeyValues(std::istream& text, const std::string& path) {
    std::vector<KeyValue> items;
    std::string line;
    for (std::size_t number = 1; std::getline(text, line); ++number) {
        const std::string_view content = trim(line);
        if (content.empty() || content.front() == '#') {
            continue;
        }
        const std::size_t equals = content.find('=');
        if (equals == std::string_view::npos) {
            throw KeyValueError(
                errorAt(path, {.line = number}, "нужна строка вида «ключ = значение»"));
        }
        KeyValue item{std::string(trim(content.substr(0, equals))),
                      std::string(trim(content.substr(equals + 1))), number};
        if (std::any_of(items.begin(), items.end(),
                        [&item](const KeyValue& other) { return other.key == item.key; })) {
            throw KeyValueError(errorAt(path, item, "ключ " + item.key + " уже задан выше"));
        }
        items.push_back(std::move(item));
    }
    return items;
}

std::string errorAt(const std::string& path, const KeyValue& item, const std::string& message) {
    return path + ":" + std::to_string(item.line) + ": " + message;
}

std::string_view trim(std::string_view text) {
    constexpr std::string_view kSpaces = " \t\r";
    const std::size_t first = text.find_first_not_of(kSpaces);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

} // namespace platform::passport
