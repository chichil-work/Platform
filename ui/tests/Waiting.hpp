#pragma once

#include <QCoreApplication>
#include <chrono>
#include <functional>
#include <thread>

namespace platform::ui::test {

// Крутит очередь Qt, пока done не вернёт true. false - за 30 секунд не дождались.
inline bool waitFor(const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

} // namespace platform::ui::test
