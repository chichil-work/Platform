#pragma once

#include <platform/storage/Reorganization.hpp>
#include <platform/storage/ServerModule.hpp>

namespace platform::server {

// Обновления служебного модуля platform: встроенные пользователи и их логины.
storage::ModuleUpdates platformUpdates();

// Серверная часть служебного модуля.
class PlatformServerModule final : public storage::ServerModule {
public:
    const kernel::Module& shared() const override;
    storage::ModuleUpdates updates() const override;
};

} // namespace platform::server
