#include "BackgroundRun.hpp"

#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace platform::server {

namespace {

[[noreturn]] void fail(const std::string& what, int error) {
    throw std::runtime_error(what + ": " + std::generic_category().message(error));
}

class Descriptor {
public:
    explicit Descriptor(int value) : value_(value) {}
    Descriptor(Descriptor&& other) noexcept : value_(std::exchange(other.value_, -1)) {}
    Descriptor& operator=(Descriptor&&) = delete;
    ~Descriptor() { reset(); }

    int get() const { return value_; }
    void reset() {
        if (value_ >= 0) {
            close(std::exchange(value_, -1));
        }
    }

private:
    int value_;
};

Descriptor openFile(const std::filesystem::path& path, int flags) {
    Descriptor file(open(path.c_str(), flags | O_CLOEXEC, S_IRUSR | S_IWUSR | S_IRGRP));
    if (file.get() < 0) {
        fail("Не удалось открыть " + path.string(), errno);
    }
    return file;
}

void redirect(int from, const Descriptor& target) {
    if (dup2(target.get(), from) < 0) {
        fail("Не удалось перенаправить вывод сервера", errno);
    }
}

// Код завершения процесса, который не дошёл до detach.
int exitCode(pid_t process) {
    int status = 0;
    while (waitpid(process, &status, 0) < 0) {
        if (errno != EINTR) {
            fail("Не удалось дождаться запуска сервера", errno);
        }
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    std::cerr << "Сервер прерван при запуске, сигнал " << WTERMSIG(status) << '\n';
    return 1;
}

} // namespace

std::filesystem::path logPath(const std::string& configured) {
    if (!configured.empty()) {
        return std::filesystem::absolute(configured);
    }
    const std::filesystem::path name = std::filesystem::path("platform") / "server.log";
    const char* state = std::getenv("XDG_STATE_HOME");
    if (state != nullptr && std::filesystem::path(state).is_absolute()) {
        return state / name;
    }
    const char* home = std::getenv("HOME");
    if (home != nullptr && std::filesystem::path(home).is_absolute()) {
        return std::filesystem::path(home) / ".local" / "state" / name;
    }
    throw std::runtime_error("Куда писать журнал сервера, неизвестно: домашнего каталога нет. "
                             "Задайте в файле настроек строку «log = ПУТЬ»");
}

int runInBackground(const std::filesystem::path& log,
                    const std::function<int(const std::function<void()>& detach)>& serve) {
    std::error_code error;
    std::filesystem::create_directories(log.parent_path(), error);
    if (error) {
        throw std::runtime_error("Не удалось создать каталог " + log.parent_path().string() + ": " +
                                 error.message());
    }
    const Descriptor journal = openFile(log, O_WRONLY | O_CREAT | O_APPEND);
    // Один байт - сервер запущен. Закрылся без него - процесс завершился раньше.
    std::array<int, 2> ends{};
    if (pipe2(ends.data(), O_CLOEXEC) != 0) {
        fail("Не удалось запустить сервер в фоне", errno);
    }
    Descriptor reader(ends[0]);
    Descriptor writer(ends[1]);
    // Иначе недописанное напечатают оба процесса.
    std::cout.flush();
    const pid_t child = fork();
    if (child < 0) {
        fail("Не удалось запустить сервер в фоне", errno);
    }
    if (child == 0) {
        reader.reset();
        return serve([&journal, &writer] {
            std::cout.flush();
            // Своя сессия: закрытие терминала и Ctrl+C в нём сервера больше не касаются.
            if (setsid() < 0) {
                fail("Не удалось отделить сервер от терминала", errno);
            }
            redirect(STDIN_FILENO, openFile("/dev/null", O_RDONLY));
            redirect(STDOUT_FILENO, journal);
            redirect(STDERR_FILENO, journal);
            const char ready = 1;
            if (write(writer.get(), &ready, 1) != 1) {
                fail("Не удалось сообщить о запуске сервера", errno);
            }
            writer.reset();
        });
    }
    writer.reset();
    char ready = 0;
    ssize_t count = 0;
    do {
        count = read(reader.get(), &ready, 1);
    } while (count < 0 && errno == EINTR);
    return count == 1 ? 0 : exitCode(child);
}

} // namespace platform::server
