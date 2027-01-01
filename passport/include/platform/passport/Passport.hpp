#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <istream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace platform::passport {

// Паспорт или каталог модулей не прочитан.
class PassportError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Версия платформы или модуля: 2.3.0. В требованиях бывает короче: 2 - это 2.0.0.
struct Version {
    std::array<std::uint32_t, 3> parts{};

    // nullopt, если это не от одного до трёх чисел через точку.
    static std::optional<Version> parse(std::string_view text);
    std::string toString() const;

    friend auto operator<=>(const Version&, const Version&) = default;
};

// Какая версия платформы или другого модуля нужна: "trade >=2 <3".
struct Requirement {
    std::string name;
    // Не меньше.
    std::optional<Version> from = {};
    // Строго меньше.
    std::optional<Version> before = {};

    bool accepts(const Version& version) const;
    std::string toString() const;
};

// Заголовки другого модуля, с которыми собран этот.
struct ModuleHeaders {
    std::string name;
    std::string hash;
};

// Одна библиотека модуля.
struct ModuleLibrary {
    // Имя файла в каталоге модуля.
    std::string file;
    std::string sha256;
    // Ключ сборки (D-118).
    std::string buildKey;
};

// Паспорт модуля (D-088): по нему видно, подойдёт ли модуль, ещё до загрузки его кода. Создаёт его
// сборка модуля, см. platform_write_passports в cmake/PlatformModules.cmake.
struct Passport {
    std::string name;
    Version version;
    // Платформа ("platform") и модули, от которых зависит этот.
    std::vector<Requirement> requirements;
    // Хеш его открытых заголовков.
    std::string headers;
    std::vector<ModuleHeaders> builtWith;
    // Интерфейсы ядра, которые он реализует: "platform.print/1". Пока только читаются (D-088).
    std::vector<std::string> provides;
    ModuleLibrary shared;
    // nullopt - модуль собран без сервера.
    std::optional<ModuleLibrary> server;
    // nullopt - у модуля нет своих форм (D-149).
    std::optional<ModuleLibrary> client = {};
};

// path - только для текста ошибок. PassportError, если паспорт неполный, повреждён или написан в
// другом формате.
Passport parsePassport(std::istream& text, const std::string& path);

} // namespace platform::passport
