#include "ServedInfobase.hpp"

#include "StopSignalsBlock.hpp"

#include <utility>

namespace platform::server {

ServedInfobase::ServedInfobase(std::shared_ptr<OpenInfobase> opened) : opened_(std::move(opened)) {
    // Создающий поток сети сам их блокирует, но полагаться на это не стоит.
    const StopSignalsBlock block;
    workers_ = std::make_unique<boost::asio::thread_pool>(opened_->poolSize());
}

ServedInfobase::~ServedInfobase() {
    workers_->join();
}

std::shared_ptr<ServedInfobase> ServedInfobases::serve(std::shared_ptr<OpenInfobase> opened) {
    std::erase_if(served_, [](const auto& item) { return item.second.expired(); });
    std::weak_ptr<ServedInfobase>& slot = served_[opened.get()];
    std::shared_ptr<ServedInfobase> served = slot.lock();
    if (!served) {
        served = std::make_shared<ServedInfobase>(std::move(opened));
        slot = served;
    }
    return served;
}

} // namespace platform::server
