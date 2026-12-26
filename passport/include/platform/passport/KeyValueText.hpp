#pragma once

#include <cstddef>
#include <istream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace platform::passport {

// Ошибка в тексте "ключ = значение". Начинается с пути и номера строки: "server.conf:3: ...".
class KeyValueError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct KeyValue {
    std::string key = {};
    std::string value = {};
    // Номер строки, с единицы.
    std::size_t line = 0;
};

// Текст файла настроек сервера и паспорта модуля. Пустые строки и строки, которые начинаются с #,
// пропускаются. KeyValueError, если в строке нет = или ключ повторяется.
std::vector<KeyValue> parseKeyValues(std::istream& text, const std::string& path);

// Ошибка в этой строке файла path.
std::string errorAt(const std::string& path, const KeyValue& item, const std::string& message);

// Без пробелов по краям.
std::string_view trim(std::string_view text);

} // namespace platform::passport
