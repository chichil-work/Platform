#include <platform/kernel/DynamicLibrary.hpp>
#include <platform/kernel/Error.hpp>

#include <windows.h>

#include <string>
#include <system_error>
#include <utility>

namespace platform::kernel {

DynamicLibrary::DynamicLibrary(std::filesystem::path file) : file_(std::move(file)) {
    // Флаги поиска работают только с полным путём и обратными чертами.
    const std::filesystem::path full = std::filesystem::absolute(file_).make_preferred();
    // Без окна «Неисправный образ»: об ошибке скажет исключение.
    DWORD mode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &mode);
    // Библиотеки, которые нужны ей самой, - из каталога программы, своего и системного, но не из
    // текущего каталога и не из PATH.
    handle_ = LoadLibraryExW(full.c_str(), nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const auto error = static_cast<int>(GetLastError());
    SetThreadErrorMode(mode, nullptr);
    if (handle_ == nullptr) {
        throw KernelError("Библиотека не загружена: " + full.string() + ": " +
                          std::system_category().message(error));
    }
}

const std::filesystem::path& DynamicLibrary::file() const noexcept {
    return file_;
}

void* DynamicLibrary::find(const char* name) const {
    const FARPROC address = GetProcAddress(static_cast<HMODULE>(handle_), name);
    if (address == nullptr) {
        throw KernelError("В библиотеке " + file_.string() + " нет функции " + name);
    }
    return reinterpret_cast<void*>(address);
}

} // namespace platform::kernel
