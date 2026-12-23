#include "InfobaseRegistry.hpp"

#include <exception>
#include <optional>
#include <utility>

namespace platform::server {

InfobaseRegistry::InfobaseRegistry(InfobaseManager& manager, std::size_t poolSize,
                                   std::vector<std::unique_ptr<OpenInfobase>> opened,
                                   std::unique_ptr<storage::Connection> serverLock, Log log)
    : manager_(manager), poolSize_(poolSize), log_(std::move(log)),
      watchesList_(serverLock != nullptr), serverLock_(std::move(serverLock)) {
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
    if (listLost_) {
        return {nullptr, Refusal::Unavailable};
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

bool InfobaseRegistry::check(const std::shared_ptr<OpenInfobase>& infobase) {
    if (infobase->checkLock()) {
        return true;
    }
    forget(infobase);
    return false;
}

void InfobaseRegistry::checkConnections() {
    std::vector<std::shared_ptr<OpenInfobase>> infobases;
    {
        const std::lock_guard lock(mutex_);
        for (const auto& [name, infobase] : opened_) {
            infobases.push_back(infobase);
        }
    }
    for (const std::shared_ptr<OpenInfobase>& infobase : infobases) {
        check(infobase);
    }
    // После баз: если PostgreSQL перезапускали, о каждой из них уже написано.
    if (watchesList_) {
        checkServerLock();
    }
}

void InfobaseRegistry::clear() {
    {
        const std::lock_guard lock(mutex_);
        opened_.clear();
    }
    const std::lock_guard list(listMutex_);
    serverLock_.reset();
}

std::shared_ptr<OpenInfobase> InfobaseRegistry::find(const std::string& name) {
    std::shared_ptr<OpenInfobase> infobase;
    {
        const std::lock_guard lock(mutex_);
        const auto found = opened_.find(name);
        if (found != opened_.end()) {
            infobase = found->second;
        }
    }
    // Потерю уже заметили, а убрать ещё не успели.
    if (infobase && infobase->isLost()) {
        forget(infobase);
        return nullptr;
    }
    return infobase;
}

void InfobaseRegistry::forget(const std::shared_ptr<OpenInfobase>& lost) {
    const std::string& name = lost->infobase().name;
    {
        const std::lock_guard lock(mutex_);
        const auto found = opened_.find(name);
        // Под этим именем уже может быть открытая заново.
        if (found == opened_.end() || found->second != lost) {
            return;
        }
        opened_.erase(found);
    }
    logLost(name);
}

void InfobaseRegistry::checkServerLock() {
    const std::lock_guard list(listMutex_);
    if (serverLock_ && serverLock_->isAlive()) {
        return;
    }
    // Ждёт начатую проверку закрытой базы: открытая ею база закроется вместе с остальными.
    const std::lock_guard checking(checking_);
    serverLock_.reset();
    bool taken = false;
    try {
        serverLock_ = manager_.lockServer();
        taken = serverLock_ == nullptr;
    } catch (const std::exception&) {
        // PostgreSQL не отвечает: следующая проверка попробует снова.
    }
    listLost_ = serverLock_ == nullptr;
    if (listLost_) {
        // Если список занят, вместо строк о каждой базе - одна общая.
        closeAll(!taken);
    }
    if (taken && !listTaken_) {
        log_("Список информационных баз занял другой сервер, базы закрыты");
    }
    listTaken_ = taken;
}

void InfobaseRegistry::closeAll(bool report) {
    std::map<std::string, std::shared_ptr<OpenInfobase>> closed;
    {
        const std::lock_guard lock(mutex_);
        closed.swap(opened_);
    }
    for (const auto& [name, infobase] : closed) {
        infobase->close();
        if (report) {
            logLost(name);
        }
    }
}

void InfobaseRegistry::logLost(const std::string& name) {
    log_(name + ": потеряна связь с PostgreSQL, база закрыта");
}

} // namespace platform::server
