#include "RunProgram.hpp"

#include <windows.h>

#include <cstddef>
#include <stdexcept>
#include <system_error>

namespace platform::client {

namespace {

[[noreturn]] void fail(const std::filesystem::path& program, DWORD error) {
    throw std::runtime_error("Не удалось запустить " + program.string() + ": " +
                             std::system_category().message(static_cast<int>(error)));
}

// Командную строку программа делит на аргументы сама. Правила - у CommandLineToArgvW: перед
// кавычкой внутри - обратная черта, а черты, которые уже стояли перед кавычкой, удваиваются.
std::wstring quoted(const std::wstring& argument) {
    std::wstring text = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t symbol : argument) {
        if (symbol == L'"') {
            text.append(slashes + 1, L'\\');
        }
        slashes = symbol == L'\\' ? slashes + 1 : 0;
        text += symbol;
    }
    return text.append(slashes, L'\\') + L'"';
}

// Ctrl+C консоль сообщает всем своим программам сразу. Загрузчик его не замечает.
BOOL WINAPI ignoreInterrupt(DWORD event) {
    return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT ? TRUE : FALSE;
}

} // namespace

int runProgram(const std::filesystem::path& program, const std::vector<std::string>& arguments) {
    std::wstring command = quoted(program.wstring());
    for (const std::string& argument : arguments) {
        const std::filesystem::path wide(std::u8string(argument.begin(), argument.end()));
        command += L' ' + quoted(wide.native());
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    SetConsoleCtrlHandler(ignoreInterrupt, TRUE);
    // Наследуются и перенаправленные ввод с выводом.
    const BOOL started = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, 0,
                                        nullptr, nullptr, &startup, &process);
    const DWORD error = GetLastError();
    DWORD code = 0;
    if (started != FALSE) {
        WaitForSingleObject(process.hProcess, INFINITE);
        GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    SetConsoleCtrlHandler(ignoreInterrupt, FALSE);
    if (started == FALSE) {
        fail(program, error);
    }
    return static_cast<int>(code);
}

} // namespace platform::client
