#pragma once

#include "InfobaseModules.hpp"
#include <platform/passport/ModuleLoader.hpp>
#include <platform/storage/ServerModule.hpp>

#include <filesystem>
#include <vector>

namespace platform::server {

// Модули, с которыми работает сервер (D-058).
struct InstalledModules {
    // Каталог, откуда они взяты, и что в нём не подошло.
    passport::CatalogReport catalog;
    // platform и загруженные модули, зависимости раньше зависящих.
    std::vector<const storage::ServerModule*> modules;
};

// Негодный модуль остаётся незагруженным, остальные работают: базы, которым он нужен, сервер не
// откроет (D-089).
InstalledModules loadInstalledModules(const std::filesystem::path& folder);

// Схема, обновления, демо-данные и обработчики этих модулей. Зависимости раньше зависящих.
Configuration configurationOf(const std::vector<const storage::ServerModule*>& modules);

} // namespace platform::server
