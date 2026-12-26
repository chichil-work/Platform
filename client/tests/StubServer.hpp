#pragma once

#include "TestCertificate.hpp"
#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/protocol/MessageChannel.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/ssl/stream_base.hpp>
#include <boost/asio/use_awaitable.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <thread>
#include <utility>

namespace platform::client::test {

// Что заглушка делает с запросом.
enum class StubReply {
    // Ничего.
    None,
    // Закрывает соединение.
    HangUp,
    // Сообщает свою версию, на всё остальное отвечает ошибкой Internal.
    Refuse,
};

// Вместо сервера приложений: свободный порт 127.0.0.1, свой сертификат, базы за ним нет.
class StubServer {
public:
    explicit StubServer(StubReply reply, std::string version = std::string(kernel::version()),
                        long certificateValidFor = 3600)
        : reply_(reply), version_(std::move(version)), certificate_(certificateValidFor) {
        tls_.use_certificate_chain_file(certificate_.certificateFile());
        tls_.use_private_key_file(certificate_.keyFile(), boost::asio::ssl::context::pem);
        boost::asio::co_spawn(context_, serve(), boost::asio::detached);
        thread_ = std::thread([this] { context_.run(); });
    }
    StubServer(const StubServer&) = delete;
    StubServer& operator=(const StubServer&) = delete;
    ~StubServer() {
        context_.stop();
        thread_.join();
    }

    ServerAddress address() const { return {"127.0.0.1", port_, certificate_.certificateFile()}; }

private:
    using Tcp = boost::asio::ip::tcp;

    boost::asio::awaitable<void> serve() {
        for (;;) {
            Tcp::socket accepted = co_await acceptor_.async_accept(boost::asio::use_awaitable);
            auto channel = std::make_unique<protocol::MessageChannel>(std::move(accepted), tls_);
            boost::asio::co_spawn(context_, answer(std::move(channel)), boost::asio::detached);
        }
    }

    boost::asio::awaitable<void> answer(std::unique_ptr<protocol::MessageChannel> channel) {
        constexpr std::size_t kMaxBytes = 65536;
        try {
            co_await channel->stream().async_handshake(boost::asio::ssl::stream_base::server,
                                                       boost::asio::use_awaitable);
            for (;;) {
                const protocol::v1::Envelope request = co_await channel->read(kMaxBytes);
                if (reply_ == StubReply::HangUp) {
                    co_return;
                }
                if (reply_ == StubReply::None) {
                    continue;
                }
                protocol::v1::Envelope reply;
                reply.set_request(request.request());
                if (request.has_server_info_request()) {
                    reply.mutable_server_info()->set_platform_version(version_);
                } else {
                    reply.mutable_error()->set_code(protocol::v1::ERROR_CODE_INTERNAL);
                }
                co_await channel->write(reply);
            }
        } catch (const std::exception&) {
            // Клиент ушёл или не доверяет сертификату.
        }
    }

    const StubReply reply_;
    const std::string version_;
    const TestCertificate certificate_;
    boost::asio::ssl::context tls_{boost::asio::ssl::context::tls_server};
    boost::asio::io_context context_{1};
    Tcp::acceptor acceptor_{context_, Tcp::endpoint(boost::asio::ip::make_address("127.0.0.1"), 0)};
    const std::uint16_t port_ = acceptor_.local_endpoint().port();
    std::thread thread_;
};

} // namespace platform::client::test
