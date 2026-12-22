#include "InfobaseRegistry.hpp"

#include <optional>
#include <utility>

namespace platform::server {

InfobaseRegistry::InfobaseRegistry(InfobaseManager& manager, std::size_t poolSize,
                                   std::vector<std::unique_ptr<OpenInfobase>> opened, Log log)
    : manager_(manager), poolSize_(poolSize), log_(std::move(log)) {
    for (std::unique_ptr<OpenInfobase>& infobase : opened) {
        const std::string name = infobase->infobase().name;
        opened_.emplace(name, std::move(infobase));
    }
}

InfobaseRegistry::Attempt InfobaseRegistry::open(const std::string& name) {
    if (std::shared_ptr<OpenInfobase> infobase = find(name)) {
        return {std::move(infobase), Refusal::None};
    }
    const std::unique_lock checking(checking_, std::try_to_lock);
    if (!checking) {
        return {nullptr, Refusal::Checking};
    }
    // Пока шли к блокировке, базу мог открыть другой клиент.
    if (std::shared_ptr<OpenInfobase> infobase = find(name)) {
        return {std::move(infobase), Refusal::None};
    }
    std::optional<OpenedInfobase> opened = manager_.open(name, poolSize_);
    if (!opened) {
        return {nullptr, Refusal::NotFound};
    }
    if (!opened->infobase) {
        const InfobaseState state = opened->status.state;
        const bool notUpdated =
            state == InfobaseState::NeedsUpdate || state == InfobaseState::NeedsConfirmation;
        return {nullptr, notUpdated ? Refusal::NotUpdated : Refusal::Unavailable};
    }
    std::shared_ptr<OpenInfobase> infobase = std::move(opened->infobase);
    {
        const std::lock_guard lock(mutex_);
        opened_.emplace(name, infobase);
    }
    log_(name + ": открыта");
    return {std::move(infobase), Refusal::None};
}

void InfobaseRegistry::clear() {
    const std::lock_guard lock(mutex_);
    opened_.clear();
}

std::shared_ptr<OpenInfobase> InfobaseRegistry::find(const std::string& name) {
    const std::lock_guard lock(mutex_);
    const auto found = opened_.find(name);
    return found == opened_.end() ? nullptr : found->second;
}

} // namespace platform::server
