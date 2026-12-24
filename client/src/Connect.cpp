#include "Connect.hpp"

#include <boost/asio/connect.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
#include <boost/asio/ssl/verify_mode.hpp>
#include <boost/asio/this_coro.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/system/error_code.hpp>
#include <boost/system/system_error.hpp>

namespace platform::client {

namespace asio = boost::asio;

using tcp = asio::ip::tcp;

std::unique_ptr<protocol::MessageChannel>
createChannel(asio::io_context& context, asio::ssl::context& tls, const ServerAddress& address) {
    protocol::requireModernTls(tls);
    boost::system::error_code error;
    tls.load_verify_file(address.trustedCertificates, error);
    if (error) {
        throw ConnectionError("Не удалось прочитать доверенные сертификаты " +
                              address.trustedCertificates + ": " + error.message());
    }
    auto channel = std::make_unique<protocol::MessageChannel>(tcp::socket(context), tls);
    channel->stream().set_verify_mode(asio::ssl::verify_peer);
    channel->stream().set_verify_callback(asio::ssl::host_name_verification(address.host));
    return channel;
}

asio::awaitable<tcp::resolver::results_type> resolveServer(ServerAddress address) {
    tcp::resolver resolver(co_await asio::this_coro::executor);
    const std::string port = std::to_string(address.port);
    co_return co_await resolver.async_resolve(address.host, port, asio::use_awaitable);
}

asio::awaitable<void> connectChannel(protocol::MessageChannel& channel,
                                     tcp::resolver::results_type endpoints) {
    co_await asio::async_connect(channel.stream().lowest_layer(), endpoints, asio::use_awaitable);
    channel.stream().lowest_layer().set_option(tcp::no_delay(true));
    co_await channel.stream().async_handshake(asio::ssl::stream_base::client, asio::use_awaitable);
}

std::string describeFailure(const ServerAddress& address, const std::exception& error,
                            bool expired) {
    const auto* failure = dynamic_cast<const boost::system::system_error*>(&error);
    if (failure == nullptr) {
        return error.what();
    }
    const std::string server = address.host + ":" + std::to_string(address.port);
    if (expired) {
        return "Сервер " + server + " не ответил вовремя";
    }
    return "Нет связи с сервером " + server + ": " + failure->code().message();
}

} // namespace platform::client
