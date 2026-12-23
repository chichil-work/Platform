#pragma once

#include <platform/storage/Connection.hpp>

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace platform::server {

// Подключения к одной базе для запросов клиентов (D-062). Открываются по мере надобности, не больше
// size сразу; возвращённые выдаются снова, оборванные закрываются (D-082). Брать можно из разных
// потоков. Пул должен пережить выданные подключения.
class ConnectionPool {
public:
    using Connect = std::function<std::unique_ptr<storage::Connection>()>;

    // Подключение из пула. Деструктор возвращает его в пул.
    class Lease {
    public:
        Lease(Lease&& other) noexcept;
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        Lease& operator=(Lease&&) = delete;
        ~Lease();

        storage::Connection& operator*() const noexcept { return *connection_; }
        storage::Connection* operator->() const noexcept { return connection_.get(); }

    private:
        friend class ConnectionPool;
        Lease(ConnectionPool& pool, std::unique_ptr<storage::Connection> connection) noexcept;

        ConnectionPool* pool_;
        std::unique_ptr<storage::Connection> connection_;
    };

    // size - не меньше 1.
    ConnectionPool(Connect connect, std::size_t size);
    ConnectionPool(const ConnectionPool&) = delete;
    ConnectionPool& operator=(const ConnectionPool&) = delete;

    std::size_t size() const noexcept { return size_; }

    // Свободное подключение, новое, если открыто меньше size, иначе ждёт, пока вернут.
    // Не удалось подключиться - StorageError, место в пуле остаётся свободным. После close -
    // тоже StorageError.
    Lease acquire();
    // Закрывает свободные подключения, выданные закроются при возврате. Ждущие в acquire получают
    // StorageError.
    void close() noexcept;

private:
    void release(std::unique_ptr<storage::Connection> connection) noexcept;
    void closeIdle() noexcept;

    Connect connect_;
    std::size_t size_;
    std::mutex mutex_;
    std::condition_variable released_;
    // Ёмкость - size_, поэтому возврат в пул не выделяет память.
    std::vector<std::unique_ptr<storage::Connection>> idle_;
    // Открыто сейчас, вместе с выданными.
    std::size_t opened_ = 0;
    bool closed_ = false;
};

} // namespace platform::server
