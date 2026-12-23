#include "ConnectionPool.hpp"

#include <platform/storage/StorageError.hpp>

#include <utility>

namespace platform::server {

namespace {

constexpr const char* kClosed = "Подключение к базе потеряно";

} // namespace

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
    released_.wait(lock, [this] { return closed_ || !idle_.empty() || opened_ < size_; });
    if (closed_) {
        throw storage::StorageError(kClosed);
    }
    if (!idle_.empty()) {
        std::unique_ptr<storage::Connection> connection = std::move(idle_.back());
        idle_.pop_back();
        return Lease(*this, std::move(connection));
    }
    ++opened_;
    // Подключение долгое: остальные в это время берут и возвращают свои.
    lock.unlock();
    std::unique_ptr<storage::Connection> connection;
    try {
        connection = connect_();
    } catch (...) {
        lock.lock();
        --opened_;
        lock.unlock();
        released_.notify_one();
        throw;
    }
    Lease lease(*this, std::move(connection));
    // Пока подключались, пул могли закрыть: тогда lease закроет подключение.
    lock.lock();
    const bool closed = closed_;
    // До выхода: lease, возвращая подключение, берёт mutex_ сам.
    lock.unlock();
    if (closed) {
        throw storage::StorageError(kClosed);
    }
    return lease;
}

void ConnectionPool::close() noexcept {
    {
        const std::lock_guard lock(mutex_);
        closed_ = true;
    }
    closeIdle();
}

void ConnectionPool::release(std::unique_ptr<storage::Connection> connection) noexcept {
    const bool broken = !connection->isOpen();
    {
        const std::lock_guard lock(mutex_);
        if (broken || closed_) {
            --opened_;
        } else {
            idle_.push_back(std::move(connection));
        }
    }
    released_.notify_one();
    // Скорее всего, свободные оборваны тоже (D-082). Не вернувшееся в пул закрывается на выходе.
    if (broken) {
        closeIdle();
    }
}

void ConnectionPool::closeIdle() noexcept {
    // По одному: idle_ сохраняет ёмкость, а подключения разрушаются без mutex_.
    for (;;) {
        std::unique_ptr<storage::Connection> connection;
        {
            const std::lock_guard lock(mutex_);
            if (idle_.empty()) {
                break;
            }
            connection = std::move(idle_.back());
            idle_.pop_back();
            --opened_;
        }
    }
    released_.notify_all();
}

} // namespace platform::server
