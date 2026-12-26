#include <platform/kernel/DynamicLibrary.hpp>
#include <platform/kernel/Error.hpp>

#include <dlfcn.h>

#include <string>
#include <utility>

namespace platform::kernel {

DynamicLibrary::DynamicLibrary(std::filesystem::path file) : file_(std::move(file)) {
    // Имя без каталога dlopen искал бы в системных каталогах.
    const std::filesystem::path full = std::filesystem::absolute(file_);
    // RTLD_NOW: всё, чего библиотеке не хватает, видно сразу, а не посреди работы.
    handle_ = dlopen(full.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle_ == nullptr) {
        // Путь в тексте dlerror уже есть.
        throw KernelError(std::string("Библиотека не загружена: ") + dlerror());
    }
}

const std::filesystem::path& DynamicLibrary::file() const noexcept {
    return file_;
}

void* DynamicLibrary::find(const char* name) const {
    void* const address = dlsym(handle_, name);
    if (address == nullptr) {
        throw KernelError("В библиотеке " + file_.string() + " нет функции " + name);
    }
    return address;
}

} // namespace platform::kernel
