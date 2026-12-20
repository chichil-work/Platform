#include "ConnectionPool.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using platform::server::ConnectionPool;
using platform::storage::Connection;

namespace {

// Пулу не важно, что за подключение: он их только хранит и выдаёт.
class FakeConnection : public Connection {
public:
    std::string serverVersion() override { return "fake"; }
    const platform::storage::SqlDialect& dialect() const noexcept override { std::abort(); }
    std::unique_ptr<platform::storage::Transaction> begin() override { return nullptr; }
    std::unique_ptr<platform::storage::Transaction> beginSnapshot() override { return nullptr; }
    bool tryLockTables() override { return true; }
    void execute(const std::vector<std::string>& /*statements*/) override {}
};

} // namespace

TEST(ConnectionPool, ReusesConnectionsAndWaitsForFree) {
    std::atomic<int> opened = 0;
    ConnectionPool pool(
        [&opened] {
            ++opened;
            return std::make_unique<FakeConnection>();
        },
        2);
    std::optional<ConnectionPool::Lease> first(pool.acquire());
    const Connection* firstConnection = &**first;
    const ConnectionPool::Lease second = pool.acquire();
    EXPECT_EQ(opened.load(), 2);

    auto third = std::async(std::launch::async, [&pool] { return &*pool.acquire(); });
    EXPECT_EQ(third.wait_for(std::chrono::milliseconds(100)), std::future_status::timeout);
    first.reset();
    EXPECT_EQ(third.get(), firstConnection);
    EXPECT_EQ(opened.load(), 2);
}
