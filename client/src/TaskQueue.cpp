#include <platform/client/TaskQueue.hpp>

#include <utility>

namespace platform::client {

void TaskQueue::post(std::function<void()> task) {
    {
        const std::lock_guard lock(mutex_);
        tasks_.push_back(std::move(task));
    }
    added_.notify_one();
}

Executor TaskQueue::executor() {
    return [this](std::function<void()> task) { post(std::move(task)); };
}

bool TaskQueue::runUntil(const std::function<bool()>& done, std::chrono::milliseconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        std::function<void()> task;
        {
            std::unique_lock lock(mutex_);
            if (!added_.wait_until(lock, deadline, [this] { return !tasks_.empty(); })) {
                return false;
            }
            task = std::move(tasks_.front());
            tasks_.pop_front();
        }
        task();
    }
    return true;
}

} // namespace platform::client
