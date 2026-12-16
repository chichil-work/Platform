#include "InstalledModules.hpp"

#include "PlatformMigrations.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/trade/TradeMigrations.hpp>
#include <platform/trade/TradeModule.hpp>

#include <utility>

namespace platform::server {

Configuration installedModules() {
    kernel::SchemaBuilder builder;
    kernel::addPlatformModule(builder);
    trade::addTradeModule(builder);
    return {std::move(builder).build(), {platformMigrations(), trade::tradeMigrations()}};
}

} // namespace platform::server
