#include "QtExecutor.hpp"

#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QObject>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace platform::ui {
namespace {

TEST(QtExecutor, RunsTasksInOrderInThreadOfContext) {
    QObject context;
    std::vector<std::string> failures;
    const client::Executor executor =
        qtExecutor(context, [&failures](const std::string& text) { failures.push_back(text); });
    std::vector<int> done;
    std::vector<std::thread::id> threads;

    std::thread producer([&] {
        for (int number = 0; number < 3; ++number) {
            executor([&, number] {
                threads.push_back(std::this_thread::get_id());
                if (number == 1) {
                    throw std::runtime_error("задача сломалась");
                }
                done.push_back(number);
            });
        }
    });
    producer.join();
    EXPECT_TRUE(threads.empty());

    QCoreApplication::processEvents();

    EXPECT_EQ(done, (std::vector<int>{0, 2}));
    EXPECT_EQ(failures, std::vector<std::string>{"задача сломалась"});
    EXPECT_EQ(threads, std::vector<std::thread::id>(3, std::this_thread::get_id()));
}

} // namespace
} // namespace platform::ui
