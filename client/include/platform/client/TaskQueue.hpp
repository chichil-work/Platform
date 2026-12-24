#pragma once

#include <platform/client/AsyncConnection.hpp>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

namespace platform::client {

// Очередь задач одного потока, для консоли и тестов (D-096). У окон вместо неё очередь Qt.
class TaskQueue {
public:
    TaskQueue() = default;
    TaskQueue(const TaskQueue&) = delete;
    TaskQueue& operator=(const TaskQueue&) = delete;

    // Из любого потока.
    void post(std::function<void()> task);
    // Для AsyncConnection и Workspace. Очередь должна жить дольше них.
    Executor executor();
    // Выполняет задачи по одной в текущем потоке, пока done не вернёт true. false - очередь пуста,
    // а limit вышел. Исключение задачи уходит вызывающему, остальные задачи остаются в очереди.
    bool runUntil(const std::function<bool()>& done, std::chrono::milliseconds limit);

private:
    std::mutex mutex_;
    std::condition_variable added_;
    std::deque<std::function<void()>> tasks_;
};

// Ждёт ответа. request получает Callback<T> и отправляет с ним запрос, а задачи очереди выполняются
// до ответа. Возвращает ответ или бросает его исключение. За сроком следит соединение.
template <typename T, typename Request> T waitReply(TaskQueue& queue, const Request& request) {
    const auto answer = std::make_shared<std::unique_ptr<Result<T>>>();
    request(Callback<T>(
        [answer](Result<T> result) { *answer = std::make_unique<Result<T>>(std::move(result)); }));
    while (!queue.runUntil([&answer] { return *answer != nullptr; }, std::chrono::hours(1))) {
    }
    return (*answer)->get();
}

} // namespace platform::client
