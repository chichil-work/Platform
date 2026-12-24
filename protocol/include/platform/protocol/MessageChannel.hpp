#pragma once

#include <platform/protocol/envelope.pb.h>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/ssl/stream.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace platform::protocol {

// Оставляет TLS 1.2 и новее (D-063).
void requireModernTls(boost::asio::ssl::context& tls);

// Сообщения поверх TCP + TLS, одинаково на клиенте и сервере (D-063). Кадр - 4 байта длины, старший
// первым, и Envelope. Ошибки связи - boost::system::system_error, неверный кадр - ProtocolError;
// после любой из них соединение не использовать.
//
// Все вызовы - из одного потока, того, где работает io_context. Канал живёт дольше своих операций.
class MessageChannel {
public:
    using Socket = boost::asio::ip::tcp::socket;
    using Stream = boost::asio::ssl::stream<Socket>;

    MessageChannel(Socket socket, boost::asio::ssl::context& tls);

    // Для подключения и рукопожатия TLS.
    Stream& stream() noexcept;

    // Кадр больше maxBytes - ProtocolError до чтения его содержимого.
    boost::asio::awaitable<v1::Envelope> read(std::size_t maxBytes);
    // Следующий write - только после завершения предыдущего.
    boost::asio::awaitable<void> write(const v1::Envelope& message);

    // Закроет соединение через timeout, если срок не перенести и не отменить.
    void expiresAfter(std::chrono::milliseconds timeout);
    // Срок уже прошёл - закроет сразу.
    void expiresAt(std::chrono::steady_clock::time_point deadline);
    void cancelDeadline();
    // Соединение закрыто по сроку.
    bool expired() const noexcept;

    // Байты в сети вместе с TLS, но без заголовков TCP.
    std::uint64_t bytesSent() const noexcept;
    std::uint64_t bytesReceived() const noexcept;

    // Начатые операции завершатся с ошибкой.
    void close() noexcept;

private:
    struct Core;

    boost::asio::awaitable<void> send(std::string frame);

    // Общий с обработчиком срока: тот может сработать уже после канала.
    std::shared_ptr<Core> core_;
};

} // namespace platform::protocol
