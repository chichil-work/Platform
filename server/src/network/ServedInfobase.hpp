#pragma once

#include "InfobaseManager.hpp"

#include <boost/asio/thread_pool.hpp>

#include <map>
#include <memory>

namespace platform::server {

// Открытая база, с которой работают сессии (D-083). У неё свои рабочие потоки, их столько же,
// сколько подключений в пуле, поэтому поток базы не ждёт подключения. Задания потокам держат
// OpenInfobase, а не этот объект: деструктор ждёт потоки и в них самих выполняться не должен.
// Только из потока сети.
class ServedInfobase {
public:
    explicit ServedInfobase(std::shared_ptr<OpenInfobase> opened);
    ServedInfobase(const ServedInfobase&) = delete;
    ServedInfobase& operator=(const ServedInfobase&) = delete;
    // Дожидается своих потоков.
    ~ServedInfobase();

    const std::shared_ptr<OpenInfobase>& opened() const noexcept { return opened_; }
    boost::asio::thread_pool& workers() noexcept { return *workers_; }

private:
    std::shared_ptr<OpenInfobase> opened_;
    std::unique_ptr<boost::asio::thread_pool> workers_;
};

// Одна ServedInfobase на открытую базу, пока есть хоть одна сессия. Только из потока сети.
class ServedInfobases {
public:
    std::shared_ptr<ServedInfobase> serve(std::shared_ptr<OpenInfobase> opened);

private:
    // Живой ServedInfobase держит свою OpenInfobase, поэтому её адрес не достанется другой.
    std::map<const OpenInfobase*, std::weak_ptr<ServedInfobase>> served_;
};

} // namespace platform::server
