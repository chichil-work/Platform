#include <platform/client/UserFiles.hpp>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace platform::client {

namespace {

[[noreturn]] void fail(const std::filesystem::path& file, int error) {
    throw std::runtime_error("Не удалось заблокировать " + file.string() + ": " +
                             std::generic_category().message(error));
}

int openLock(const std::filesystem::path& file) {
    const int descriptor = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (descriptor < 0) {
        fail(file, errno);
    }
    return descriptor;
}

// 0 или номер ошибки. Сигнал ожидание не прерывает.
int lockFile(int descriptor, int operation) {
    while (::flock(descriptor, operation) != 0) {
        if (errno != EINTR) {
            return errno;
        }
    }
    return 0;
}

// Пусто, если переменной нет или в ней не полный путь: такой XDG велит не учитывать.
std::filesystem::path folderFrom(const char* variable) {
    const char* value = std::getenv(variable);
    const std::filesystem::path folder = value == nullptr ? "" : value;
    return folder.is_absolute() ? folder : std::filesystem::path();
}

// Каталог из переменной XDG, а без неё - standard в домашнем каталоге.
std::filesystem::path userFolder(const char* variable, const char* standard, const char* name) {
    std::filesystem::path folder = folderFrom(variable);
    if (folder.empty()) {
        const std::filesystem::path home = folderFrom("HOME");
        if (home.empty()) {
            return {};
        }
        folder = home / standard;
    }
    return folder / "platform" / name;
}

} // namespace

struct FileLock::File {
    explicit File(int opened) noexcept : descriptor(opened) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() { ::close(descriptor); }

    const int descriptor;
};

std::filesystem::path userDraftsFolder() {
    return userFolder("XDG_STATE_HOME", ".local/state", "drafts");
}

std::filesystem::path userConnectionsFolder() {
    return userFolder("XDG_CONFIG_HOME", ".config", "connections");
}

std::filesystem::path userVersionsFolder() {
    return userFolder("XDG_DATA_HOME", ".local/share", "versions");
}

FileLock FileLock::wait(const std::filesystem::path& file) {
    FileLock lock(std::make_unique<File>(openLock(file)));
    if (const int error = lockFile(lock.file_->descriptor, LOCK_EX)) {
        fail(file, error);
    }
    return lock;
}

std::optional<FileLock> FileLock::tryTake(const std::filesystem::path& file) {
    FileLock lock(std::make_unique<File>(openLock(file)));
    if (const int error = lockFile(lock.file_->descriptor, LOCK_EX | LOCK_NB)) {
        if (error == EWOULDBLOCK) {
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
