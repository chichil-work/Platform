#pragma once

#include "InfobaseRegistry.hpp"
#include "NetworkServer.hpp"
#include "TestCertificate.hpp"
#include <platform/client/ServerConnection.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace platform::server::test {

// Сервер на свободном порту 127.0.0.1. Чтобы клиент узнал сервер после перезапуска, новому передают
// сертификат прежнего.
class RunningServer {
public:
    explicit RunningServer(InfobaseManager manager, OpenedInfobases opened = {},
                           NetworkTimeouts timeouts = {},
                           std::unique_ptr<storage::Connection> serverLock = nullptr,
                           std::shared_ptr<const TestCertificate> certificate =
                               std::make_shared<TestCertificate>())
        : certificate_(std::move(certificate)), manager_(std::move(manager)),
          registry_(manager_, 1, std::move(opened.infobases), std::move(serverLock),
                    [](const std::string&) {}),
          server_(
              {"127.0.0.1", 0, certificate_->certificateFile(), certificate_->keyFile()},
              registry_, manager_.configuration(), [](const std::string&) {}, timeouts) {
        server_.start();
    }

    std::uint16_t port() const { return server_.port(); }
    client::ServerAddress address() const {
        return {"127.0.0.1", port(), certificate_->certificateFile()};
    }
    const std::shared_ptr<const TestCertificate>& certificate() const { return certificate_; }

private:
    std::shared_ptr<const TestCertificate> certificate_;
    InfobaseManager manager_;
    InfobaseRegistry registry_;
    NetworkServer server_;
};

} // namespace platform::server::test
