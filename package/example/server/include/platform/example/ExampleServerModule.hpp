#pragma once

#include <platform/storage/ServerModule.hpp>

#include <vector>

namespace platform::example {

class ExampleServerModule final : public storage::ServerModule {
public:
    const kernel::Module& shared() const override;
    storage::ModuleUpdates updates() const override;
    // Событие «перед записью»: только на сервере, запись ещё можно дополнить.
    std::vector<kernel::ValidationError>
    beforeSave(const storage::BeforeSave& event) const override;
};

} // namespace platform::example
