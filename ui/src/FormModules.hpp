#pragma once

#include <platform/client/ClientModules.hpp>
#include <platform/ui/ModuleForms.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace platform::ui {

struct ModuleForm {
    std::string module;
    const ModuleForms* forms = nullptr;
};

// Почему клиентская часть модуля не загружена.
struct ModuleProblem {
    std::string module;
    std::string text;
};

struct LoadedForms {
    // Общие части, из них строится схема базы.
    client::ClientModules modules;
    // Зависимости раньше зависящих.
    std::vector<ModuleForm> forms;
    // О негодной общей части клиент молчит, пока она не понадобится базе (D-128).
    std::vector<ModuleProblem> problems;
};

// Модули из каталога folder вместе с клиентскими частями.
LoadedForms loadForms(const std::filesystem::path& folder);

} // namespace platform::ui
