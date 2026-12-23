#pragma once

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/asio/use_awaitable.hpp>

#include <type_traits>
#include <utility>

namespace platform::server {

namespace detail {

// Функция хранится в кадре сопрограммы, поэтому принимается по значению.
template <typename Function>
boost::asio::awaitable<std::invoke_result_t<Function&>> callInCoroutine(Function function) {
    co_return function();
}

} // namespace detail

// Выполняет function в потоках workers; результат или исключение возвращается в поток
// вызывающего. Всё, что function захватывает, - по значению или живёт дольше потоков.
template <typename Function>
boost::asio::awaitable<std::invoke_result_t<Function&>>
runOnWorkers(boost::asio::thread_pool& workers, Function function) {
    return boost::asio::co_spawn(workers, detail::callInCoroutine(std::move(function)),
                                 boost::asio::use_awaitable);
}

} // namespace platform::server
