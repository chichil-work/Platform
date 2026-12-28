#pragma once

#include "Delivery.hpp"
#include "InfobaseRegistry.hpp"
#include "NetworkServer.hpp"
#include "TestCertificate.hpp"
#include <platform/client/ServerConnection.hpp>

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace platform::server::test {

using client::test::TestCertificate;

// Сервер на свободном порту 127.0.0.1. Чтобы клиент узнал сервер после перезапуска, новому передают
// сертификат прежнего.
class RunningServer {
public:
    explicit RunningServer(
        InfobaseManager manager, OpenedInfobases opened = {}, NetworkTimeouts timeouts = {},
        std::unique_ptr<storage::Connection> serverLock = nullptr,
        std::shared_ptr<const TestCertificate> certificate = std::make_shared<TestCertificate>(),
        std::shared_ptr<const Delivery> delivery = nullptr)
        : certificate_(std::move(certificate)), manager_(std::move(manager)),
          registry_(manager_, 1, std::move(opened.infobases), std::move(serverLock),
                    [](const std::string&) {}),
          server_(
              {"127.0.0.1", 0, certificate_->certificateFile(), certificate_->keyFile()}, registry_,
              [this](const std::string& text) {
                  const std::lock_guard lock(logMutex_);
                  log_ += text + '\n';
              },
              timeouts, std::move(delivery)) {
        server_.start();
    }

    std::uint16_t port() const { return server_.port(); }
    client::ServerAddress address() const {
        return {"127.0.0.1", port(), certificate_->certificateFile()};
    }
    const std::shared_ptr<const TestCertificate>& certificate() const { return certificate_; }
    // Журнал сервера.
    std::string log() const {
        const std::lock_guard lock(logMutex_);
        return log_;
    }

private:
    std::shared_ptr<const TestCertificate> certificate_;
    mutable std::mutex logMutex_;
    std::string log_;
    InfobaseManager manager_;
    InfobaseRegistry registry_;
    NetworkServer server_;
};

} // namespace platform::server::test
