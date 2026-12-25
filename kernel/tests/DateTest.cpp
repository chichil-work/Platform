#include <platform/kernel/Date.hpp>
#include <platform/kernel/Error.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <vector>

using platform::kernel::Date;
using platform::kernel::KernelError;

namespace {

Date date(const std::string& text) {
    return Date::parse(text).value();
}

} // namespace

TEST(Date, ParsesItsOwnText) {
    const std::vector<std::string> texts = {
        "2026-12-16", "2024-02-29", "1969-12-31", "0001-01-01", "9999-12-31",
    };
    for (const std::string& text : texts) {
        const auto value = Date::parse(text);
        ASSERT_TRUE(value.has_value()) << text;
        EXPECT_EQ(value->toString(), text);
    }
    EXPECT_EQ(Date{}.toString(), "1970-01-01");
    EXPECT_EQ(Date{}.sysDays().time_since_epoch().count(), 0);
}

TEST(Date, RejectsInvalidValues) {
    {
        SCOPED_TRACE("текст");
        const std::vector<std::string> invalid = {
            "",           "2026-12-1",  "2026-12-160", "26-12-16",   "16.12.2026",
            "2026/12/16", "2026-02-30", "2025-02-29",  "2026-13-01", "2026-00-01",
            "2026-12-00", "0000-01-01", "-026-12-16",  "2026-1a-16", "2026-12-16T00:00:00Z",
        };
        for (const std::string& text : invalid) {
            EXPECT_FALSE(Date::parse(text).has_value()) << text;
        }
    }
    {
        SCOPED_TRACE("конструктор");
        const std::chrono::year_month_day missing{std::chrono::year{2026}, std::chrono::February,
                                                  std::chrono::day{30}};
        EXPECT_THROW(static_cast<void>(Date(missing)), KernelError);

        const std::chrono::days step{1};
        EXPECT_THROW(static_cast<void>(Date(date("0001-01-01").sysDays() - step)), KernelError);
        EXPECT_THROW(static_cast<void>(Date(date("9999-12-31").sysDays() + step)), KernelError);
    }
}

TEST(Date, ComparesAndAddsDays) {
    {
        SCOPED_TRACE("сравнение");
        EXPECT_LT(date("2026-12-16"), date("2026-12-17"));
        EXPECT_LT(date("2026-11-30"), date("2026-12-01"));
        EXPECT_LT(date("2025-12-31"), date("2026-01-01"));
        EXPECT_EQ(date("2026-12-16"), date("2026-12-16"));
    }
    {
        SCOPED_TRACE("прибавление дней");
        const Date start = date("2024-02-28");
        EXPECT_EQ(Date(start.sysDays() + std::chrono::days{1}), date("2024-02-29"));
        EXPECT_EQ(Date(start.sysDays() + std::chrono::days{2}), date("2024-03-01"));
    }
}
