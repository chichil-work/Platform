#include <platform/client/Tabs.hpp>

#include <gtest/gtest.h>

namespace {

using platform::client::arrangeTabs;
using platform::client::RecordKey;
using platform::client::Tab;
using platform::kernel::Uuid;
using platform::protocol::FormKind;

TEST(Tabs, KeepsPlacesAndAddsNewAtEnd) {
    const RecordKey bolt{"trade_product", Uuid::generateV7()};
    const RecordKey nut{"trade_product", Uuid::generateV7()};
    const Tab units{FormKind::List, "trade_unit"};
    const Tab boltTab{FormKind::Record, bolt.record, bolt.id};
    const Tab nutTab{FormKind::Record, nut.record, nut.id};

    const std::vector<Tab> first = arrangeTabs({}, {"trade_unit"}, {bolt}, {});
    EXPECT_EQ(first, (std::vector<Tab>{units, boltTab}));
    // Открытое на другом устройстве - в конце, загруженная запись места не меняет.
    EXPECT_EQ(arrangeTabs({boltTab, units}, {"trade_unit"}, {nut}, {bolt, nut}),
              (std::vector<Tab>{boltTab, units, nutTab}));
    EXPECT_EQ(arrangeTabs({boltTab, units, nutTab}, {}, {nut}, {}), (std::vector<Tab>{nutTab}));
}

} // namespace
