#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/storage/ServerModule.hpp>

namespace platform::storage {

// Версия ABI серверной части модуля (D-058). Растёт при любом изменении ServerModule и типов,
// которые он отдаёт. Модуль, собранный с другой версией, сервер не принимает.
inline constexpr int kModuleAbiVersion = 1;

// Что модуль отдаёт серверу через точку входа.
struct ModuleEntry {
    int abiVersion = 0;
    // Имя модуля, как в platform_add_module.
    const char* name = nullptr;
    const ServerModule* module = nullptr;
};

} // namespace platform::storage

// Точка входа серверной части модуля (D-058): один раз в .cpp цели, которую получил
// platform_add_server_module, вне пространств имён. name - имя из platform_add_module,
// type - класс ServerModule модуля:
//   PLATFORM_SERVER_MODULE(trade, platform::trade::TradeServerModule)
// Точка входа общей части - PLATFORM_SHARED_MODULE в <platform/kernel/ModuleEntry.hpp>.
#define PLATFORM_SERVER_MODULE(name, type)                                                         \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::storage::ModuleEntry*                      \
        platform_module_entry_##name();                                                            \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::storage::ModuleEntry*                      \
        platform_module_entry_##name() {                                                           \
        static const type instance{};                                                              \
        static const ::platform::storage::ModuleEntry entry{                                       \
            ::platform::storage::kModuleAbiVersion, #name, &instance};                             \
        return &entry;                                                                             \
    }
