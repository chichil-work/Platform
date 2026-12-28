#include "RunProgram.hpp"

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <stdexcept>
#include <system_error>

namespace platform::client {

namespace {

[[noreturn]] void fail(const std::filesystem::path& program, int error) {
    throw std::runtime_error("Не удалось запустить " + program.string() + ": " +
                             std::generic_category().message(error));
}

// Терминал посылает Ctrl+C всем своим программам сразу. Пока объект жив, здесь его не замечают, а
// запущенная программа получает прежнюю реакцию.
class IgnoredInterrupts {
public:
    IgnoredInterrupts() {
        struct sigaction ignore {};
        ignore.sa_handler = SIG_IGN;
        sigaction(SIGINT, &ignore, &interrupt_);
        sigaction(SIGQUIT, &ignore, &quit_);
    }
    IgnoredInterrupts(const IgnoredInterrupts&) = delete;
    IgnoredInterrupts& operator=(const IgnoredInterrupts&) = delete;
    ~IgnoredInterrupts() {
        sigaction(SIGINT, &interrupt_, nullptr);
        sigaction(SIGQUIT, &quit_, nullptr);
    }

    // Сигналы, которые запускаемой программе нужно вернуть.
    sigset_t restored() const {
        sigset_t signals;
        sigemptyset(&signals);
        if (interrupt_.sa_handler != SIG_IGN) {
            sigaddset(&signals, SIGINT);
        }
        if (quit_.sa_handler != SIG_IGN) {
            sigaddset(&signals, SIGQUIT);
        }
        return signals;
    }

private:
    struct sigaction interrupt_ {};
    struct sigaction quit_ {};
};

} // namespace

int runProgram(const std::filesystem::path& program, const std::vector<std::string>& arguments) {
    std::vector<std::string> words{program.string()};
    words.insert(words.end(), arguments.begin(), arguments.end());
    std::vector<char*> pointers;
    for (std::string& word : words) {
        pointers.push_back(word.data());
    }
    pointers.push_back(nullptr);

    const IgnoredInterrupts interrupts;
    const sigset_t restored = interrupts.restored();
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    posix_spawnattr_setsigdefault(&attributes, &restored);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
    pid_t process = 0;
    const int error =
        posix_spawn(&process, program.c_str(), nullptr, &attributes, pointers.data(), environ);
    posix_spawnattr_destroy(&attributes);
    if (error != 0) {
        fail(program, error);
    }
    int status = 0;
    while (waitpid(process, &status, 0) < 0) {
        if (errno != EINTR) {
            fail(program, errno);
        }
    }
    // Как у командной оболочки: прерванная сигналом программа - 128 и его номер.
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

} // namespace platform::client
