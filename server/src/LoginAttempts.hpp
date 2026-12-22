#pragma once

#include <chrono>
#include <cstddef>
#include <map>
#include <mutex>
#include <string>

namespace platform::server {

// Задержка входа после неверных паролей (D-065), своя у каждой информационной базы. Ключ - одна
// учётная запись. Каждая попытка ждёт своей очереди, поэтому параллельные соединения задержку не
// обходят. Вызывать можно из разных потоков.
class LoginAttempts {
public:
    using Clock = std::chrono::steady_clock;

    // Когда попытке входа можно проверить пароль. Пока неверных нет - сразу. После n неверных
    // попытки идут не чаще, чем раз в firstDelay * 2^(n-1), но не реже, чем раз в firstDelay * 32.
    Clock::time_point reserve(const std::string& key, std::chrono::milliseconds firstDelay,
                              Clock::time_point now);
    void failed(const std::string& key, std::chrono::milliseconds firstDelay,
                Clock::time_point now);
    // Верный пароль сбрасывает счёт.
    void succeeded(const std::string& key);

private:
    struct Entry {
        std::size_t failures = 0;
        Clock::time_point next = {};
    };

    static std::chrono::milliseconds delayAfter(std::size_t failures,
                                                std::chrono::milliseconds firstDelay);
    // Не даёт перебору случайных логинов занять всю память.
    void forgetOld(Clock::time_point now);

    std::mutex mutex_;
    std::map<std::string, Entry> entries_;
};

} // namespace platform::server
