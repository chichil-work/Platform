#pragma once

#include "InfobaseModules.hpp"
#include <platform/storage/ServerModule.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace platform::server {

// Что стало с одним модулем каталога.
struct ModuleReport {
    std::string name;
    // Из паспорта. Пусто, если паспорт не прочитан.
    std::string version = {};
    // Почему модуль не загружен. Пусто - загружен.
    std::vector<std::string> problems = {};
};

// Модули, с которыми работает сервер (D-058).
struct InstalledModules {
    // Откуда они взяты.
    std::filesystem::path folder;
    // Почему каталог не прочитан. Пусто - прочитан.
    std::string error;
    // По одному на каждый модуль каталога: загруженные - в порядке зависимостей, потом остальные.
    std::vector<ModuleReport> reports;
    // platform и загруженные модули, зависимости раньше зависящих.
    std::vector<const storage::ServerModule*> modules;
};

// Каталог модулей рядом с программой: ../lib/modules.
std::filesystem::path defaultModulesFolder();

// Загружает модули из каталога. Сначала сверяются все паспорта, и только потом выполняется код
// подошедших (D-088). Негодный модуль, а с ним и те, что от него зависят, остаётся незагруженным,
// остальные работают: базы, которым он нужен, сервер не откроет (D-089).
InstalledModules loadInstalledModules(const std::filesystem::path& folder);

// Схема, обновления и демо-данные этих модулей. Зависимости раньше зависящих.
Configuration configurationOf(const std::vector<const storage::ServerModule*>& modules);

} // namespace platform::server
