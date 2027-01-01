#pragma once

#include <platform/kernel/DynamicLibrary.hpp>
#include <platform/passport/Passport.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace platform::passport {

// Имя файла паспорта в каталоге модуля.
inline constexpr const char* kPassportFile = "module.conf";

// Программа, которая загружает модули.
struct Host {
    // Версия платформы.
    Version version;
    // Ключи сборки, с которыми собрана она сама.
    std::string sharedKey;
    // nullopt - серверные части ей не нужны.
    std::optional<std::string> serverKey = {};
    // nullopt - окон у неё нет, клиентские части не нужны.
    std::optional<std::string> clientKey = {};
};

// Один подкаталог каталога модулей.
struct CatalogModule {
    // Имя подкаталога, оно же имя модуля.
    std::string name;
    std::filesystem::path folder;
    // nullopt - паспорта нет или он не прочитан, причина в problems.
    std::optional<Passport> passport = {};
    // Почему модуль загружать нельзя. Пусто - можно.
    std::vector<std::string> problems = {};
    // Почему нельзя загружать клиентскую часть. Остальному модулю это не мешает.
    std::vector<std::string> clientProblems = {};
};

// Читает паспорта всех модулей и сверяет их с программой, друг с другом и с файлами библиотек. Код
// модулей при этом не выполняется. Модуль не подходит и тогда, когда не подходит тот, от которого
// он зависит. Сначала - подходящие, зависимости раньше зависящих, потом остальные.
// PassportError, если каталог не прочитан.
std::vector<CatalogModule> readCatalog(const std::filesystem::path& folder, const Host& host);

// Загружает библиотеку модуля и ещё раз сверяет ключ, теперь с тем, что вкомпилирован в неё
// (D-088). PassportError, если он другой, KernelError, если библиотека не загружается.
kernel::DynamicLibrary openLibrary(const CatalogModule& module, const ModuleLibrary& library);

} // namespace platform::passport
