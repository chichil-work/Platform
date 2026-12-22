#include "LoginAttempts.hpp"

#include <algorithm>

namespace platform::server {

namespace {

// После такого числа неверных попыток задержка больше не растёт.
constexpr std::size_t kMaxDoublings = 6;
constexpr std::size_t kMaxEntries = 10000;
constexpr auto kForgetAfter = std::chrono::minutes(15);

} // namespace

std::chrono::milliseconds LoginAttempts::delayAfter(std::size_t failures,
                                                    std::chrono::milliseconds firstDelay) {
    if (failures == 0) {
        return std::chrono::milliseconds(0);
    }
    return firstDelay * (1LL << (std::min(failures, kMaxDoublings) - 1));
}

LoginAttempts::Clock::time_point LoginAttempts::reserve(const std::string& key,
                                                        std::chrono::milliseconds firstDelay,
                                                        Clock::time_point now) {
    const std::lock_guard lock(mutex_);
    const auto found = entries_.find(key);
    if (found == entries_.end()) {
        return now;
    }
    Entry& entry = found->second;
    const Clock::time_point slot = std::max(now, entry.next);
    entry.next = slot + delayAfter(entry.failures, firstDelay);
    return slot;
}

void LoginAttempts::failed(const std::string& key, std::chrono::milliseconds firstDelay,
                           Clock::time_point now) {
    const std::lock_guard lock(mutex_);
    if (entries_.size() >= kMaxEntries) {
        forgetOld(now);
    }
    Entry& entry = entries_[key];
    entry.failures = std::min(entry.failures + 1, kMaxDoublings);
    entry.next = std::max(entry.next, now + delayAfter(entry.failures, firstDelay));
}

void LoginAttempts::succeeded(const std::string& key) {
    const std::lock_guard lock(mutex_);
    entries_.erase(key);
}

void LoginAttempts::forgetOld(Clock::time_point now) {
    std::erase_if(entries_,
                  [now](const auto& item) { return item.second.next + kForgetAfter < now; });
}

} // namespace platform::server
