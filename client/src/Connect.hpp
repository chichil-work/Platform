#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/protocol/MessageChannel.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>

#include <exception>
#include <memory>
#include <string>

// Подключение к серверу, общее для ServerConnection и AsyncConnection.
namespace platform::client {

// Канал, который ещё не подключён, и доверенные сертификаты для него. ConnectionError, если файл
// сертификатов не читается. tls должен жить дольше канала.
std::unique_ptr<protocol::MessageChannel> createChannel(boost::asio::io_context& context,
                                                        boost::asio::ssl::context& tls,
                                                        const ServerAddress& address);

// Поиск имени прервать нельзя: пока система его ищет, срок канала не действует.
boost::asio::awaitable<boost::asio::ip::tcp::resolver::results_type>
resolveServer(ServerAddress address);

// Подключается и проверяет сертификат.
boost::asio::awaitable<void> connectChannel(protocol::MessageChannel& channel,
                                            boost::asio::ip::tcp::resolver::results_type endpoints);

// Текст для пользователя: почему нет связи. channel - канал, на котором случилась ошибка, nullptr -
// до него не дошло.
std::string describeFailure(const ServerAddress& address, const std::exception& error,
                            protocol::MessageChannel* channel);

} // namespace platform::client
