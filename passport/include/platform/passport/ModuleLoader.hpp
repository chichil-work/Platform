#pragma once

#include <platform/kernel/Module.hpp>
#include <platform/passport/ModuleCatalog.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace platform::passport {

// Что стало с одним модулем каталога.
struct ModuleReport {
    std::string name;
    // Из паспорта. Пусто, если паспорт не прочитан.
    std::string version = {};
    // Почему модуль не загружен. Пусто - загружен.
    std::vector<std::string> problems = {};
    // Почему не загружена клиентская часть. Модуль при этом может быть загружен.
    std::vector<std::string> clientProblems = {};
};

// Каталог модулей после загрузки.
struct CatalogReport {
    std::filesystem::path folder;
    // Почему каталог не прочитан. Пусто - прочитан.
    std::string error = {};
    // По одному на каждый модуль каталога: загруженные - в порядке зависимостей, потом остальные.
    std::vector<ModuleReport> modules = {};

    // nullptr - такого модуля в каталоге нет.
    const ModuleReport* find(const std::string& name) const;
};

// Каталог, в котором лежит bin с этой программой: пакет, поставка или каталог версии клиента.
std::filesystem::path programRoot();

// Каталог модулей рядом с программой: ../lib/modules.
std::filesystem::path defaultModulesFolder();

// Берёт модуль в программу. shared - его общая часть, живёт до конца процесса. Исключение значит,
// что модуль не подошёл: причина - его текст.
using TakeModule = std::function<void(const CatalogModule& module, const kernel::Module& shared)>;

// Берёт клиентскую часть модуля из её загруженной библиотеки. Исключение значит, что она не
// подошла: причина - его текст.
using TakeClientPart =
    std::function<void(const CatalogModule& module, const kernel::DynamicLibrary& library)>;

// Загружает модули из каталога. Сначала сверяются все паспорта, и только потом выполняется код
// подошедших (D-088): для каждого загружается общая часть и вызывается take, зависимости раньше
// зависящих. Негодный модуль, а с ним и те, что от него зависят, остаётся незагруженным, остальные
// работают. Клиентская часть, если она есть и подходит, отдаётся takeClient после общей.
CatalogReport loadCatalog(const std::filesystem::path& folder, const Host& host,
                          const TakeModule& take, const TakeClientPart& takeClient = {});

} // namespace platform::passport
