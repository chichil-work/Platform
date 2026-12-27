#pragma once

#include <platform/storage/ServerModule.hpp>

namespace platform::example {

class ExampleServerModule final : public storage::ServerModule {
public:
    const kernel::Module& shared() const override;
    storage::ModuleUpdates updates() const override;
};

} // namespace platform::example
