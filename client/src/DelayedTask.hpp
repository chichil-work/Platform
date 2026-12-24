#pragma once

#include <platform/client/AsyncConnection.hpp>

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <stop_token>
#include <thread>

namespace platform::client {

// Ставит задачу в очередь Executor через delay после start. У самой очереди таймера нет: связи, а с
// ней и сетевого потока, в это время может не быть.
class DelayedTask {
public:
    DelayedTask(Executor executor, std::chrono::milliseconds delay, std::function<void()> task);
    DelayedTask(const DelayedTask&) = delete;
    DelayedTask& operator=(const DelayedTask&) = delete;

    // Срок уже идёт - ничего не меняет.
    void start();

private:
    void run(const std::stop_token& stop);

    const Executor executor_;
    const std::chrono::milliseconds delay_;
    const std::function<void()> task_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    bool started_ = false;
    // Последним: деструктор останавливает поток раньше, чем исчезнет остальное.
    std::jthread thread_;
};

} // namespace platform::client
