#include "Connect.hpp"

#include <boost/asio/connect.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
#include <boost/asio/ssl/verify_context.hpp>
#include <boost/asio/ssl/verify_mode.hpp>
#include <boost/asio/this_coro.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/system/error_code.hpp>
#include <boost/system/system_error.hpp>
#include <openssl/ssl.h>
#include <openssl/x509_vfy.h>

namespace platform::client {

namespace asio = boost::asio;

using tcp = asio::ip::tcp;

namespace {

// Почему не принят сертификат сервера. Пусто - дело не в нём.
std::string describeCertificate(const ServerAddress& address, protocol::MessageChannel& channel) {
    const long result = SSL_get_verify_result(channel.stream().native_handle());
    switch (result) {
    case X509_V_OK:
        return {};
    case X509_V_ERR_HOSTNAME_MISMATCH:
        return "в сертификате сервера нет адреса " + address.host +
               ". Подключитесь по адресу из сертификата или попросите администратора выпустить "
               "сертификат с этим адресом";
    case X509_V_ERR_CERT_HAS_EXPIRED:
        return "срок действия сертификата сервера истёк. Администратору нужно выпустить новый";
    case X509_V_ERR_CERT_NOT_YET_VALID:
        return "срок действия сертификата сервера ещё не начался. Проверьте дату и время на этой "
               "машине и на сервере";
    case X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT:
    case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT:
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY:
    case X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE:
    // Доверенный сертификат с тем же именем, но с другим ключом: например, прежний.
    case X509_V_ERR_CERT_SIGNATURE_FAILURE:
        return "сертификату сервера нет доверия: он не из файла " + address.trustedCertificates +
               ". Возьмите у администратора сертификат, с которым сервер работает сейчас";
    default:
        return std::string("сертификат сервера не прошёл проверку: ") +
               X509_verify_cert_error_string(result);
    }
}

} // namespace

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
    const auto verify = [hasAddress = asio::ssl::host_name_verification(address.host)](
                            bool trusted, asio::ssl::verify_context& certificate) {
        const bool accepted = hasAddress(trusted, certificate);
        if (trusted && !accepted) {
            // Сам OpenSSL причину не узнает: адрес проверяет не он.
            X509_STORE_CTX_set_error(certificate.native_handle(), X509_V_ERR_HOSTNAME_MISMATCH);
        }
        return accepted;
    };
    channel->stream().set_verify_callback(verify);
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
                            protocol::MessageChannel* channel) {
    const auto* failure = dynamic_cast<const boost::system::system_error*>(&error);
    if (failure == nullptr) {
        return error.what();
    }
    const std::string server = address.host + ":" + std::to_string(address.port);
    if (channel != nullptr && channel->expired()) {
        return "Сервер " + server + " не ответил вовремя";
    }
    if (channel != nullptr) {
        if (const std::string reason = describeCertificate(address, *channel); !reason.empty()) {
            return "Нет связи с сервером " + server + ": " + reason;
        }
    }
    return "Нет связи с сервером " + server + ": " + failure->code().message();
}

} // namespace platform::client
