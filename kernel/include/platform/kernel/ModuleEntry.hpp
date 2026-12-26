#pragma once

#include <platform/kernel/BuildKey.hpp>
#include <platform/kernel/Export.hpp>
#include <platform/kernel/Module.hpp>

namespace platform::kernel {

// Функция, которая есть в каждой библиотеке модуля и возвращает её ключ сборки. Её вызывают первой,
// когда ещё не известно, подходит ли модуль, поэтому имя и вид не меняются никогда (D-118).
using ModuleBuildKeyFunction = const char*();
inline constexpr const char* kModuleBuildKeyFunction = "platform_module_build_key";

} // namespace platform::kernel

#define PLATFORM_MODULE_BUILD_KEY(key)                                                             \
    extern "C" PLATFORM_MODULE_EXPORT const char* platform_module_build_key();                     \
    extern "C" PLATFORM_MODULE_EXPORT const char* platform_module_build_key() {                    \
        return key;                                                                                \
    }

// Точка входа общей части модуля (D-058): один раз в .cpp цели SHARED_TARGET, вне пространств имён.
// name - имя из platform_add_module, type - класс kernel::Module модуля:
//   PLATFORM_SHARED_MODULE(trade, platform::trade::TradeModule)
// Объект модуля один и живёт до конца процесса. Кроме точки входа и ключа из библиотеки модуля
// ничего не видно (D-118): и клиент, и серверная часть получают модуль через неё.
#define PLATFORM_SHARED_MODULE(name, type)                                                         \
    PLATFORM_MODULE_BUILD_KEY(PLATFORM_KERNEL_BUILD_KEY)                                           \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::kernel::Module*                            \
        platform_shared_module_##name();                                                           \
    extern "C" PLATFORM_MODULE_EXPORT const ::platform::kernel::Module*                            \
        platform_shared_module_##name() {                                                          \
        static const type instance{};                                                              \
        return &instance;                                                                          \
    }
