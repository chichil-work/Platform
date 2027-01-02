#include "ValueFormat.hpp"

#include <gtest/gtest.h>

#include <QString>
#include <optional>

namespace platform::ui {
namespace {

// Человеку значения показываются не так, как в консоли.
TEST(ValueFormat, ShowsAndReadsAsPeopleWrite) {
    EXPECT_EQ(shownValue(kernel::Value(true)).toStdString(), "Да");
    EXPECT_EQ(shownValue(kernel::Value(kernel::Decimal(150, 2))).toStdString(), "1,50");
    EXPECT_EQ(shownValue(kernel::Value()).toStdString(), "");
    const std::optional<kernel::Value> moment = parseLocalTime(QStringLiteral("29.12.2026 10:14"));
    ASSERT_TRUE(moment.has_value());
    EXPECT_EQ(shownValue(*moment).toStdString(), "29.12.2026 10:14");
    EXPECT_FALSE(parseLocalTime(QStringLiteral("вчера")).has_value());
}

} // namespace
} // namespace platform::ui
