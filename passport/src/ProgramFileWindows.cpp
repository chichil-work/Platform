#include "ProgramFile.hpp"

#include <windows.h>

#include <string>
#include <system_error>

namespace platform::passport {

std::filesystem::path programFile() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD size =
            GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (size == 0) {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(),
                                    "Не удалось узнать каталог программы");
        }
        // Путь не поместился - обрезан ровно по размеру строки.
        if (size < path.size()) {
            path.resize(size);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

} // namespace platform::passport
