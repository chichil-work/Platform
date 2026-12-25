#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/Error.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <vector>

using platform::kernel::DateTime;
using platform::kernel::KernelError;

namespace {

DateTime dateTime(const std::string& text) {
    return DateTime::parse(text).value();
}

} // namespace

TEST(DateTime, ParsesItsOwnText) {
    {
        SCOPED_TRACE("свой текст");
        const std::vector<std::string> texts = {
            "2026-12-16T10:20:30.123456Z", "2024-02-29T23:59:59.000001Z",
            "1969-12-31T23:59:59.500000Z", "0001-01-01T00:00:00.000000Z",
            "9999-12-31T23:59:59.999999Z",
        };
        for (const std::string& text : texts) {
            const auto value = DateTime::parse(text);
            ASSERT_TRUE(value.has_value()) << text;
            EXPECT_EQ(value->toString(), text);
        }

        const DateTime now = DateTime::now();
        EXPECT_EQ(DateTime::parse(now.toString()), now);
    }
    EXPECT_EQ(DateTime{}.toString(), "1970-01-01T00:00:00.000000Z");
    {
        SCOPED_TRACE("доли секунды");
        EXPECT_EQ(dateTime("1970-01-01T00:00:00Z").timePoint().time_since_epoch().count(), 0);
        EXPECT_EQ(dateTime("1970-01-01T00:00:00.5Z").timePoint().time_since_epoch().count(),
                  500'000);
        EXPECT_EQ(dateTime("1970-01-01T00:00:00.05Z").timePoint().time_since_epoch().count(),
                  50'000);
        EXPECT_EQ(dateTime("1970-01-01T00:00:00.123Z").timePoint().time_since_epoch().count(),
                  123'000);
        EXPECT_EQ(dateTime("1970-01-01T00:00:01.000001Z").timePoint().time_since_epoch().count(),
                  1'000'001);
    }
    EXPECT_EQ(dateTime("1969-12-31T23:59:59.5Z").timePoint().time_since_epoch().count(), -500'000);
}

TEST(DateTime, RejectsInvalidValues) {
    {
        SCOPED_TRACE("текст");
        const std::vector<std::string> invalid = {
            "",
            "Z",
            "2026-12-16",
            "2026-12-16T10:20:30",
            "2026-12-16T10:20:30z",
            "2026-12-16 10:20:30Z",
            "2026-12-16T10:20:30+03:00",
            "2026-12-16T10:20Z",
            "2026-12-16T10:20:30.Z",
            "2026-12-16T10:20:30.1234567Z",
            "2026-12-16T10:20:30.12a456Z",
            "2026-12-16T10:20:30,5Z",
            "2026-02-30T10:20:30Z",
            "2025-02-29T10:20:30Z",
            "2026-13-01T10:20:30Z",
            "2026-00-01T10:20:30Z",
            "2026-12-00T10:20:30Z",
            "2026-12-16T24:00:00Z",
            "2026-12-16T10:60:30Z",
            "2026-12-16T10:20:60Z",
            "0000-01-01T00:00:00Z",
            "-026-12-16T10:20:30Z",
            "2026-12-16T10:20:30ZZ",
        };
        for (const std::string& text : invalid) {
            EXPECT_FALSE(DateTime::parse(text).has_value()) << text;
        }
    }
    {
        SCOPED_TRACE("конструктор");
        const DateTime::TimePoint first = dateTime("0001-01-01T00:00:00Z").timePoint();
        const DateTime::TimePoint last = dateTime("9999-12-31T23:59:59.999999Z").timePoint();
        const std::chrono::microseconds step{1};
        EXPECT_NO_THROW(static_cast<void>(DateTime(first)));
        EXPECT_NO_THROW(static_cast<void>(DateTime(last)));
        EXPECT_THROW(static_cast<void>(DateTime(first - step)), KernelError);
        EXPECT_THROW(static_cast<void>(DateTime(last + step)), KernelError);
    }
}

TEST(DateTime, Compares) {
    const DateTime earlier = dateTime("2026-12-16T10:20:30Z");
    const DateTime later = dateTime("2026-12-16T10:20:30.000001Z");
    EXPECT_LT(earlier, later);
    EXPECT_NE(earlier, later);
    EXPECT_EQ(earlier, dateTime("2026-12-16T10:20:30.000000Z"));
}
