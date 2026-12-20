#include "ConnectionPool.hpp"

#include <utility>

namespace platform::server {

ConnectionPool::Lease::Lease(ConnectionPool& pool,
                             std::unique_ptr<storage::Connection> connection) noexcept
    : pool_(&pool), connection_(std::move(connection)) {}

ConnectionPool::Lease::Lease(Lease&& other) noexcept
    : pool_(other.pool_), connection_(std::move(other.connection_)) {}

ConnectionPool::Lease::~Lease() {
    if (connection_) {
        pool_->release(std::move(connection_));
    }
}

ConnectionPool::ConnectionPool(Connect connect, std::size_t size)
    : connect_(std::move(connect)), size_(size) {
    idle_.reserve(size_);
}

ConnectionPool::Lease ConnectionPool::acquire() {
    std::unique_lock lock(mutex_);
    released_.wait(lock, [this] { return !idle_.empty() || opened_ < size_; });
    if (!idle_.empty()) {
        std::unique_ptr<storage::Connection> connection = std::move(idle_.back());
        idle_.pop_back();
        return Lease(*this, std::move(connection));
    }
    ++opened_;
    // Подключение долгое: остальные в это время берут и возвращают свои.
    lock.unlock();
    try {
        return Lease(*this, connect_());
    } catch (...) {
        lock.lock();
        --opened_;
        lock.unlock();
        released_.notify_one();
        throw;
    }
}

void ConnectionPool::release(std::unique_ptr<storage::Connection> connection) noexcept {
    {
        const std::lock_guard lock(mutex_);
        idle_.push_back(std::move(connection));
    }
    released_.notify_one();
}

} // namespace platform::server
