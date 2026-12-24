#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>

namespace platform::client {

// Очередь задач одного потока, для консоли и тестов (D-096). У окон вместо неё очередь Qt.
class TaskQueue {
public:
    TaskQueue() = default;
    TaskQueue(const TaskQueue&) = delete;
    TaskQueue& operator=(const TaskQueue&) = delete;

    // Из любого потока.
    void post(std::function<void()> task);
    // Выполняет задачи по одной в текущем потоке, пока done не вернёт true. false - очередь пуста,
    // а limit вышел. Исключение задачи уходит вызывающему, остальные задачи остаются в очереди.
    bool runUntil(const std::function<bool()>& done, std::chrono::milliseconds limit);

private:
    std::mutex mutex_;
    std::condition_variable added_;
    std::deque<std::function<void()>> tasks_;
};

} // namespace platform::client
