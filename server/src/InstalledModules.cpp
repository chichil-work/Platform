#include "InstalledModules.hpp"

#include "PlatformUpdates.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/trade/TradeDemoData.hpp>
#include <platform/trade/TradeModule.hpp>
#include <platform/trade/TradeUpdates.hpp>

#include <utility>

namespace platform::server {

Configuration installedModules() {
    kernel::SchemaBuilder builder;
    kernel::addPlatformModule(builder);
    trade::addTradeModule(builder);
    return {std::move(builder).build(),
            {platformUpdates(), trade::tradeUpdates()},
            trade::tradeDemoData};
}

} // namespace platform::server
