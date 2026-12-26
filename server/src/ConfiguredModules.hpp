#pragma once

#include "InfobaseModules.hpp"
#include "InstalledModules.hpp"

#include <filesystem>
#include <istream>
#include <optional>
#include <string>
#include <vector>

namespace platform::server {

// Модули из файла настроек базы: строка "modules = trade, acme" (D-116). Пустое значение - только
// модуль platform, он есть в каждой базе. SettingsError с путём и номером строки, если строки нет,
// ключ неизвестен, а имя неверное или повторяется.
std::vector<std::string> parseInfobaseModules(std::istream& text, const std::string& path);

// Набор каждой базы задаёт администратор в файле folder/ИМЯ.conf (D-116). Файла нет - остаётся
// набор, записанный в самой базе: из-за пропавшего файла данные не откладываются.
class ConfiguredModules final : public InfobaseModules {
public:
    ConfiguredModules(std::filesystem::path folder, InstalledModules installed);

    ModuleSet select(const std::string& infobase,
                     const std::vector<std::string>& stored) const override;
    std::optional<int> version(const std::string& module) const override;

private:
    // Почему база с модулями names не соберётся. source - откуда они взяты.
    std::vector<std::string> problemsOf(const std::vector<std::string>& names,
                                        const std::string& source) const;
    // Образец файла: все модули, которые сервер загрузил.
    std::string sample() const;

    std::filesystem::path folder_;
    InstalledModules installed_;
};

} // namespace platform::server
