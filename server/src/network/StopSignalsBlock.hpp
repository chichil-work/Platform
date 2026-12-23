#pragma once

#include <pthread.h>

#include <csignal>

namespace platform::server {

// Пока жив, новые потоки рождаются с заблокированными SIGINT и SIGTERM.
class StopSignalsBlock {
public:
    StopSignalsBlock() noexcept {
        sigset_t signals;
        sigemptyset(&signals);
        sigaddset(&signals, SIGINT);
        sigaddset(&signals, SIGTERM);
        pthread_sigmask(SIG_BLOCK, &signals, &previous_);
    }
    StopSignalsBlock(const StopSignalsBlock&) = delete;
    StopSignalsBlock& operator=(const StopSignalsBlock&) = delete;
    ~StopSignalsBlock() { pthread_sigmask(SIG_SETMASK, &previous_, nullptr); }

private:
    sigset_t previous_{};
};

} // namespace platform::server
