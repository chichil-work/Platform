#include <platform/protocol/MessageChannel.hpp>
#include <platform/protocol/RecordCodec.hpp>

#include <boost/asio/buffer.hpp>
#include <boost/asio/read.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/write.hpp>
#include <boost/system/error_code.hpp>
#include <openssl/bio.h>
#include <openssl/ssl.h>

#include <array>
#include <utility>

namespace platform::protocol {

namespace asio = boost::asio;

namespace {

constexpr std::size_t kHeaderBytes = 4;

std::string toFrame(const v1::Envelope& message) {
    const std::size_t size = message.ByteSizeLong();
    if (size > kMaxMessageBytes) {
        throw ProtocolError("Сообщение слишком большое: " + std::to_string(size) + " байт");
    }
    std::string frame;
    frame.reserve(kHeaderBytes + size);
    for (std::size_t i = 0; i < kHeaderBytes; ++i) {
        frame.push_back(static_cast<char>((size >> (8 * (kHeaderBytes - 1 - i))) & 0xFFU));
    }
    if (!message.AppendToString(&frame)) {
        throw ProtocolError("Не удалось записать сообщение");
    }
    return frame;
}

} // namespace

struct MessageChannel::Core {
    Core(Socket socket, asio::ssl::context& tls)
        : stream(std::move(socket), tls), deadline(stream.get_executor()) {}

    void close() noexcept {
        boost::system::error_code ignored;
        stream.lowest_layer().close(ignored);
    }

    Stream stream;
    asio::steady_timer deadline;
    bool expired = false;
};

void requireModernTls(asio::ssl::context& tls) {
    using Context = asio::ssl::context;
    tls.set_options(Context::default_workarounds | Context::no_sslv2 | Context::no_sslv3 |
                    Context::no_tlsv1 | Context::no_tlsv1_1);
}

MessageChannel::MessageChannel(Socket socket, asio::ssl::context& tls)
    : core_(std::make_shared<Core>(std::move(socket), tls)) {}

MessageChannel::Stream& MessageChannel::stream() noexcept {
    return core_->stream;
}

asio::awaitable<v1::Envelope> MessageChannel::read(std::size_t maxBytes) {
    std::array<unsigned char, kHeaderBytes> header{};
    co_await asio::async_read(core_->stream, asio::buffer(header), asio::use_awaitable);
    std::size_t size = 0;
    for (const unsigned char byte : header) {
        size = (size << 8U) | byte;
    }
    if (size > maxBytes) {
        throw ProtocolError("Сообщение слишком большое: " + std::to_string(size) + " байт");
    }
    std::string bytes(size, '\0');
    co_await asio::async_read(core_->stream, asio::buffer(bytes), asio::use_awaitable);
    v1::Envelope message;
    if (!message.ParseFromString(bytes)) {
        throw ProtocolError("Сообщение повреждено");
    }
    co_return message;
}

asio::awaitable<void> MessageChannel::write(const v1::Envelope& message) {
    // Не сопрограмма: сообщение превращается в байты сразу и дальше не нужно.
    return send(toFrame(message));
}

asio::awaitable<void> MessageChannel::send(std::string frame) {
    co_await asio::async_write(core_->stream, asio::buffer(frame), asio::use_awaitable);
}

void MessageChannel::expiresAfter(std::chrono::milliseconds timeout) {
    expiresAt(std::chrono::steady_clock::now() + timeout);
}

void MessageChannel::expiresAt(std::chrono::steady_clock::time_point deadline) {
    core_->deadline.expires_at(deadline);
    core_->deadline.async_wait(
        [weak = std::weak_ptr<Core>(core_)](const boost::system::error_code& error) {
            const std::shared_ptr<Core> core = weak.lock();
            // Срок могли перенести, когда обработчик уже стоял в очереди.
            if (error || !core || core->deadline.expiry() > std::chrono::steady_clock::now()) {
                return;
            }
            core->expired = true;
            core->close();
        });
}

void MessageChannel::cancelDeadline() {
    // Перенос в бесконечность отменяет и обработчик, который уже стоит в очереди.
    core_->deadline.expires_at(std::chrono::steady_clock::time_point::max());
}

bool MessageChannel::expired() const noexcept {
    return core_->expired;
}

// OpenSSL сам считает зашифрованные байты, которые прошли через него.
std::uint64_t MessageChannel::bytesSent() const noexcept {
    return BIO_number_written(SSL_get_wbio(core_->stream.native_handle()));
}

std::uint64_t MessageChannel::bytesReceived() const noexcept {
    return BIO_number_read(SSL_get_rbio(core_->stream.native_handle()));
}

void MessageChannel::close() noexcept {
    core_->close();
}

} // namespace platform::protocol
