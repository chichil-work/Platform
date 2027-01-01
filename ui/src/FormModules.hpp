#pragma once

#include <platform/ui/ModuleForms.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace platform::ui {

struct ModuleForm {
    std::string module;
    const ModuleForms* forms = nullptr;
};

struct LoadedForms {
    // Зависимости раньше зависящих.
    std::vector<ModuleForm> forms;
    // Почему клиентские части не загружены. О негодной общей части клиент молчит (D-128).
    std::vector<std::string> problems;
};

// Клиентские части модулей из каталога folder. Общие части загружаются вместе с ними.
LoadedForms loadForms(const std::filesystem::path& folder);

} // namespace platform::ui
