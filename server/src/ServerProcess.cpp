#include "ServerProcess.hpp"

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

// Сам заголовок glibc не объявляет функции как extern "C".
extern "C" {
#include <sys/pidfd.h>
}

namespace platform::server {

namespace {

constexpr const char* kProgram = "platform_server";
// Столько байт имени подключения хранит PostgreSQL.
constexpr std::size_t kMaxConnectionName = 63;

std::string hostName() {
    std::array<char, 256> name{};
    if (gethostname(name.data(), name.size() - 1) != 0) {
        return {};
    }
    return name.data();
}

// Имя машины важнее поставки: по нему stop отличает свой сервер от чужого.
std::string connectionName(int process, const std::string& delivery) {
    const std::string name =
        std::string(kProgram) + ' ' + std::to_string(process) + ' ' + hostName();
    if (!delivery.empty() && name.size() + 1 + delivery.size() <= kMaxConnectionName) {
        return name + ' ' + delivery;
    }
    return name.substr(0, kMaxConnectionName);
}

// Имя программы процесса: Linux хранит первые 15 букв, у platform_server их ровно столько.
std::string programOf(int process) {
    std::ifstream file("/proc/" + std::to_string(process) + "/comm");
    std::string name;
    std::getline(file, name);
    return name;
}

// Держит сам процесс, а не его номер: номер после завершения может достаться другой программе.
class ProcessHandle {
public:
    explicit ProcessHandle(int process) : process_(process), handle_(pidfd_open(process, 0)) {
        if (handle_ < 0) {
            fail(errno);
        }
    }
    ProcessHandle(const ProcessHandle&) = delete;
    ProcessHandle& operator=(const ProcessHandle&) = delete;
    ~ProcessHandle() { close(handle_); }

    void send(int signal) const {
        if (pidfd_send_signal(handle_, signal, nullptr, 0) != 0) {
            fail(errno);
        }
    }

    // true - процесс завершился.
    bool wait(std::chrono::milliseconds timeout) const {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (true) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            pollfd ended{handle_, POLLIN, 0};
            const int count =
                poll(&ended, 1, left.count() > 0 ? static_cast<int>(left.count()) : 0);
            if (count >= 0) {
                return count > 0;
            }
            if (errno != EINTR) {
                fail(errno);
            }
        }
    }

private:
    [[noreturn]] void fail(int error) const {
        std::string message = "Не удалось остановить процесс " + std::to_string(process_) + ": ";
        if (error == EPERM) {
            message += "его запустил другой пользователь. Повторите команду от его имени или через "
                       "sudo";
        } else if (error == ESRCH) {
            message += "он уже завершился";
        } else {
            message += std::generic_category().message(error);
        }
        throw std::runtime_error(message);
    }

    int process_;
    int handle_;
};

} // namespace

std::string processConnectionName(const std::string& delivery) {
    return connectionName(getpid(), delivery);
}

ServerProcess parseConnectionName(const std::string& name) {
    std::istringstream words(name);
    std::string program;
    ServerProcess process;
    if (!(words >> program >> process.id >> process.host) || program != kProgram ||
        process.id <= 0) {
        return {};
    }
    words >> process.delivery;
    process.local = name == connectionName(process.id, process.delivery);
    return process;
}

std::string outputFile(int id) {
    std::error_code error;
    const std::filesystem::path file =
        std::filesystem::read_symlink("/proc/" + std::to_string(id) + "/fd/1", error);
    return !error && std::filesystem::is_regular_file(file, error) ? file.string() : std::string();
}

bool stopProcess(int id, bool force, std::chrono::milliseconds timeout) {
    const ProcessHandle process(id);
    if (programOf(id) != kProgram) {
        throw std::runtime_error("Процесс " + std::to_string(id) +
                                 " - уже не сервер: сервер завершился, а PostgreSQL этого ещё не "
                                 "заметил. Повторите команду позже");
    }
    if (force) {
        process.send(SIGKILL);
    } else {
        process.send(SIGTERM);
        // Приостановленный через Ctrl+Z получит SIGTERM, только когда продолжит работу.
        process.send(SIGCONT);
    }
    return process.wait(timeout);
}

} // namespace platform::server
