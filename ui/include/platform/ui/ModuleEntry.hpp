#pragma once

#include <platform/kernel/ModuleEntry.hpp>
#include <platform/ui/BuildKey.hpp>
#include <platform/ui/ModuleForms.hpp>

// Точка входа клиентской части модуля (D-149): один раз в .cpp её цели, вне пространств имён.
// name - имя из platform_add_module, type - класс platform::ui::ModuleForms модуля.
#define PLATFORM_CLIENT_MODULE(name, type)                                                         \
    PLATFORM_MODULE_BUILD_KEY(PLATFORM_UI_BUILD_KEY)                                               \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::ui::ModuleForms*                           \
        platform_client_module_##name();                                                           \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::ui::ModuleForms*                           \
        platform_client_module_##name() {                                                          \
        static const type instance{};                                                              \
        return &instance;                                                                          \
    }
