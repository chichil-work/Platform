#include <platform/client/UserFiles.hpp>

#include <windows.h>

#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace platform::client {

namespace {

[[noreturn]] void fail(const std::filesystem::path& file, DWORD error) {
    throw std::runtime_error("Не удалось заблокировать " + file.string() + ": " +
                             std::system_category().message(static_cast<int>(error)));
}

HANDLE openLock(const std::filesystem::path& file) {
    // Как в Linux: другие программы могут и открыть этот файл, и удалить его.
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        fail(file, GetLastError());
    }
    return handle;
}

// 0 или номер ошибки.
DWORD lockFile(HANDLE handle, DWORD flags) {
    OVERLAPPED start{};
    return LockFileEx(handle, flags, 0, 1, 0, &start) != 0 ? 0 : GetLastError();
}

std::filesystem::path userFolder(const wchar_t* name) {
    std::wstring value(GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0), L'\0');
    value.resize(
        GetEnvironmentVariableW(L"LOCALAPPDATA", value.data(), static_cast<DWORD>(value.size())));
    const std::filesystem::path local = value;
    return local.is_absolute() ? local / L"platform" / name : std::filesystem::path();
}

} // namespace

struct FileLock::File {
    explicit File(HANDLE opened) noexcept : handle(opened) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() { CloseHandle(handle); }

    const HANDLE handle;
};

std::filesystem::path userDraftsFolder() {
    return userFolder(L"drafts");
}

std::filesystem::path userConnectionsFolder() {
    return userFolder(L"connections");
}

std::filesystem::path userVersionsFolder() {
    return userFolder(L"versions");
}

FileLock FileLock::wait(const std::filesystem::path& file) {
    FileLock lock(std::make_unique<File>(openLock(file)));
    if (const DWORD error = lockFile(lock.file_->handle, LOCKFILE_EXCLUSIVE_LOCK)) {
        fail(file, error);
    }
    return lock;
}

std::optional<FileLock> FileLock::tryTake(const std::filesystem::path& file) {
    FileLock lock(std::make_unique<File>(openLock(file)));
    if (const DWORD error =
            lockFile(lock.file_->handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY)) {
        if (error == ERROR_LOCK_VIOLATION) {
            return std::nullopt;
        }
        fail(file, error);
    }
    return lock;
}

FileLock::FileLock(std::unique_ptr<File> file) noexcept : file_(std::move(file)) {}

FileLock::FileLock(FileLock&& other) noexcept = default;

FileLock::~FileLock() = default;

} // namespace platform::client
