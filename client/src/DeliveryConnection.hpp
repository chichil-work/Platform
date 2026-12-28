#pragma once

#include "DeliveryRequests.hpp"
#include <platform/client/ConnectionTypes.hpp>
#include <platform/protocol/MessageChannel.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ssl/context.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace platform::client {

// Соединение загрузчика: только то, что сервер отвечает до входа. Каждый вызов ждёт ответа не
// дольше 30 секунд. Бросает то же, что ServerConnection.
class DeliveryConnection {
public:
    explicit DeliveryConnection(const ServerAddress& address);

    ServerInfo serverInfo();
    // Как ServerConnection::readFilePart.
    std::string readFilePart(const DeliveryFile& file, std::uint64_t offset);

private:
    protocol::v1::Envelope request(protocol::v1::Envelope message);
    boost::asio::awaitable<void> connect();
    boost::asio::awaitable<void> exchange(const protocol::v1::Envelope& message,
                                          protocol::v1::Envelope& reply);
    // Выполняет operation до конца. Обрыв и истёкший срок - ConnectionError.
    void run(boost::asio::awaitable<void> operation);

    const ServerAddress address_;
    boost::asio::io_context context_{1};
    boost::asio::ssl::context tls_{boost::asio::ssl::context::tls_client};
    std::unique_ptr<protocol::MessageChannel> channel_;
    std::uint64_t lastRequest_ = 0;
};

} // namespace platform::client
