#include "ConnectionPool.hpp"

#include <platform/storage/StorageError.hpp>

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
using platform::storage::StorageError;

namespace {

// Пулу не важно, что за подключение: он их только хранит и выдаёт.
class FakeConnection : public Connection {
public:
    std::string serverVersion() override { return "fake"; }
    bool isAlive() noexcept override { return !broken; }
    bool isOpen() const noexcept override { return !broken; }
    const platform::storage::SqlDialect& dialect() const noexcept override { std::abort(); }
    std::unique_ptr<platform::storage::Transaction> begin() override { return nullptr; }
    std::unique_ptr<platform::storage::Transaction> beginSnapshot() override { return nullptr; }
    bool tryLockTables() override { return true; }
    void limitIdleTransactions(std::chrono::milliseconds /*limit*/) override {}
    void execute(const std::vector<std::string>& /*statements*/) override {}

    // Связь оборвана.
    bool broken = false;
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

// Оборванное подключение в пул не возвращается, вместе с ним закрываются свободные (D-082).
TEST(ConnectionPool, DropsBrokenConnections) {
    int opened = 0;
    ConnectionPool pool(
        [&opened] {
            ++opened;
            return std::make_unique<FakeConnection>();
        },
        2);
    std::optional<ConnectionPool::Lease> first(pool.acquire());
    std::optional<ConnectionPool::Lease> second(pool.acquire());
    first.reset();
    static_cast<FakeConnection&>(**second).broken = true;
    second.reset();
    const ConnectionPool::Lease third = pool.acquire();
    EXPECT_EQ(opened, 3);
    const ConnectionPool::Lease fourth = pool.acquire();
    EXPECT_EQ(opened, 4);

    auto waiting = std::async(std::launch::async, [&pool] { pool.acquire(); });
    EXPECT_EQ(waiting.wait_for(std::chrono::milliseconds(100)), std::future_status::timeout);
    pool.close();
    EXPECT_THROW(waiting.get(), StorageError);
    EXPECT_THROW(pool.acquire(), StorageError);
}
