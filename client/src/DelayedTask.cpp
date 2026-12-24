#include "DelayedTask.hpp"

#include <utility>

namespace platform::client {

DelayedTask::DelayedTask(Executor executor, std::chrono::milliseconds delay,
                         std::function<void()> task)
    : executor_(std::move(executor)), delay_(delay), task_(std::move(task)),
      thread_([this](const std::stop_token& stop) { run(stop); }) {}

void DelayedTask::start() {
    {
        const std::lock_guard lock(mutex_);
        started_ = true;
    }
    changed_.notify_one();
}

void DelayedTask::run(const std::stop_token& stop) {
    std::unique_lock lock(mutex_);
    while (changed_.wait(lock, stop, [this] { return started_; })) {
        const auto deadline = std::chrono::steady_clock::now() + delay_;
        // Прервать срок может только остановка.
        changed_.wait_until(lock, stop, deadline, [] { return false; });
        if (stop.stop_requested()) {
            return;
        }
        started_ = false;
        lock.unlock();
        executor_(task_);
        lock.lock();
    }
}

} // namespace platform::client
