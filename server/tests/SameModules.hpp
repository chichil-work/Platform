#pragma once

#include "InfobaseModules.hpp"
#include <platform/kernel/Schema.hpp>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace platform::server::test {

// Один и тот же набор модулей у всех баз.
class SameModules final : public InfobaseModules {
public:
    explicit SameModules(Configuration configuration)
        : configuration_(std::make_shared<const Configuration>(std::move(configuration))) {}

    ModuleSet select(const std::string& /*infobase*/,
                     const std::vector<std::string>& /*stored*/) const override {
        return {.configuration = configuration_};
    }

    std::optional<int> version(const std::string& module) const override {
        for (const storage::ModuleUpdates& updates : configuration_->modules) {
            if (updates.module == module) {
                return updates.version;
            }
        }
        for (const kernel::ModuleDescriptor& descriptor : configuration_->schema.modules()) {
            if (descriptor.name == module) {
                return 1;
            }
        }
        return std::nullopt;
    }

private:
    std::shared_ptr<const Configuration> configuration_;
};

} // namespace platform::server::test
