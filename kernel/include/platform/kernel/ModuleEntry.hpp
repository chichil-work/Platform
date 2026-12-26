#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/Module.hpp>

// Точка входа общей части модуля (D-058): один раз в .cpp цели SHARED_TARGET, вне пространств имён.
// name - имя из platform_add_module, type - класс kernel::Module модуля:
//   PLATFORM_SHARED_MODULE(trade, platform::trade::TradeModule)
// Объект модуля один и живёт до конца процесса. Кроме точки входа из библиотеки модуля ничего не
// видно (D-118): и клиент, и серверная часть получают модуль через неё.
#define PLATFORM_SHARED_MODULE(name, type)                                                         \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::kernel::Module*                            \
        platform_shared_module_##name();                                                           \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::kernel::Module*                            \
        platform_shared_module_##name() {                                                          \
        static const type instance{};                                                              \
        return &instance;                                                                          \
    }
