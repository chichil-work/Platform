#include <platform/kernel/Version.hpp>

#include <gtest/gtest.h>

TEST(Version, NotEmpty) {
    EXPECT_FALSE(platform::kernel::version().empty());
}

TEST(Version, MatchesProjectVersion) {
    EXPECT_EQ(platform::kernel::version(), PLATFORM_EXPECTED_VERSION);
}
