#pragma once

#include <platform/kernel/ModuleEntry.hpp>
#include <platform/storage/BuildKey.hpp>
#include <platform/storage/ServerModule.hpp>

// Точка входа серверной части модуля (D-058): один раз в .cpp цели, которую получил
// platform_add_server_module, вне пространств имён. name - имя из platform_add_module,
// type - класс ServerModule модуля:
//   PLATFORM_SERVER_MODULE(trade, platform::trade::TradeServerModule)
// Точка входа общей части - PLATFORM_SHARED_MODULE в <platform/kernel/ModuleEntry.hpp>.
#define PLATFORM_SERVER_MODULE(name, type)                                                         \
    PLATFORM_MODULE_BUILD_KEY(PLATFORM_STORAGE_BUILD_KEY)                                          \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::storage::ServerModule*                     \
        platform_server_module_##name();                                                           \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::storage::ServerModule*                     \
        platform_server_module_##name() {                                                          \
        static const type instance{};                                                              \
        return &instance;                                                                          \
    }
