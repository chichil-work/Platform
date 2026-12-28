#include "DeliveryConnection.hpp"

#include "Connect.hpp"
#include <platform/protocol/Protocol.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/system/system_error.hpp>

#include <chrono>
#include <exception>
#include <utility>

namespace platform::client {

namespace asio = boost::asio;
namespace v1 = protocol::v1;

namespace {

constexpr std::chrono::seconds kTimeout{30};

} // namespace

DeliveryConnection::DeliveryConnection(const ServerAddress& address)
    : address_(address), channel_(createChannel(context_, tls_, address_)) {
    run(connect());
}

ServerInfo DeliveryConnection::serverInfo() {
    return readServerInfo(request(serverInfoRequest()));
}

std::string DeliveryConnection::readFilePart(const DeliveryFile& file, std::uint64_t offset) {
    return client::readFilePart(request(filePartRequest(file, offset)));
}

v1::Envelope DeliveryConnection::request(v1::Envelope message) {
    message.set_request(++lastRequest_);
    v1::Envelope reply;
    run(exchange(message, reply));
    if (reply.request() != lastRequest_) {
        throw protocol::ProtocolError("Сервер ответил не на тот запрос");
    }
    throwIfRefused(reply);
    return reply;
}

asio::awaitable<void> DeliveryConnection::connect() {
    const asio::ip::tcp::resolver::results_type endpoints = co_await resolveServer(address_);
    // Пока искали имя, срок мог выйти впустую: сокет ещё не был открыт.
    channel_->expiresAfter(kTimeout);
    co_await connectChannel(*channel_, endpoints);
}

asio::awaitable<void> DeliveryConnection::exchange(const v1::Envelope& message,
                                                   v1::Envelope& reply) {
    co_await channel_->write(message);
    reply = co_await channel_->read(protocol::kMaxMessageBytes);
}

void DeliveryConnection::run(asio::awaitable<void> operation) {
    std::exception_ptr failure;
    channel_->expiresAfter(kTimeout);
    asio::co_spawn(context_, std::move(operation), [this, &failure](std::exception_ptr error) {
        failure = std::move(error);
        // Без срока ждать больше нечего, и run ниже вернётся.
        channel_->cancelDeadline();
    });
    context_.restart();
    // cancelDeadline переносит срок в бесконечность, поэтому обработчик завершается сразу.
    context_.run();
    if (!failure) {
        return;
    }
    try {
        std::rethrow_exception(failure);
    } catch (const boost::system::system_error& error) {
        throw ConnectionError(describeFailure(address_, error, channel_.get()));
    }
}

} // namespace platform::client
