#pragma once

#include <platform/kernel/Export.hpp>

#include <filesystem>

namespace platform::kernel {

// Загруженная библиотека: .so на Linux, .dll под Windows. До конца процесса не выгружается: объекты
// и исключения модуля могут пережить любого, кто его загрузил (D-118).
class PLATFORM_KERNEL_EXPORT DynamicLibrary {
public:
    // KernelError, если файла нет, это не библиотека или не нашлись библиотеки, которые нужны ей
    // самой. При загрузке уже выполняется её код.
    explicit DynamicLibrary(std::filesystem::path file);

    const std::filesystem::path& file() const noexcept;

    // Функция extern "C" вида Function: library.function<int()>("name"). Вид никто не проверяет.
    // KernelError, если такой функции в библиотеке нет.
    template <typename Function> Function* function(const char* name) const {
        return reinterpret_cast<Function*>(find(name));
    }

private:
    void* find(const char* name) const;

    std::filesystem::path file_;
    void* handle_ = nullptr;
};

} // namespace platform::kernel
