#include <platform/core/Version.hpp>

#include <gtest/gtest.h>

TEST(Version, NotEmpty) {
    EXPECT_FALSE(platform::core::version().empty());
}

TEST(Version, MatchesProjectVersion) {
    EXPECT_EQ(platform::core::version(), PLATFORM_EXPECTED_VERSION);
}
