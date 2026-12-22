#include "Password.hpp"

#include "LoginAttempts.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <string>

using namespace std::chrono_literals;
using platform::server::hashPassword;
using platform::server::LoginAttempts;
using platform::server::verifyPassword;

TEST(Password, HashesWithSaltAndVerifies) {
    const std::string hash = hashPassword("секрет");
    EXPECT_EQ(hash.rfind("scrypt$15$8$1$", 0), 0U) << hash;
    EXPECT_NE(hashPassword("секрет"), hash);
    EXPECT_TRUE(verifyPassword("секрет", hash));
    EXPECT_FALSE(verifyPassword("Секрет", hash));
    EXPECT_FALSE(verifyPassword("секрет", std::nullopt));
    EXPECT_FALSE(verifyPassword("секрет", hash.substr(0, hash.size() - 4)));
    // Чужие параметры не принимаются: по ним можно было бы заставить сервер считать вечно.
    std::string costly = hash;
    costly.replace(7, 2, "30");
    EXPECT_FALSE(verifyPassword("секрет", costly));
}

TEST(LoginAttempts, DelayGrowsAndResets) {
    LoginAttempts attempts;
    const auto start = LoginAttempts::Clock::now();
    EXPECT_EQ(attempts.reserve("a", 1s, start), start);
    attempts.failed("a", 1s, start);
    EXPECT_EQ(attempts.reserve("a", 1s, start), start + 1s);
    // Параллельная попытка встаёт в очередь за предыдущей.
    EXPECT_EQ(attempts.reserve("a", 1s, start), start + 2s);
    attempts.failed("a", 1s, start + 1s);
    EXPECT_EQ(attempts.reserve("a", 1s, start + 1s), start + 3s);
    EXPECT_EQ(attempts.reserve("b", 1s, start), start);

    for (int i = 0; i < 20; ++i) {
        attempts.failed("c", 1s, start);
    }
    const auto first = attempts.reserve("c", 1s, start);
    EXPECT_EQ(attempts.reserve("c", 1s, start) - first, 32s);

    attempts.succeeded("a");
    EXPECT_EQ(attempts.reserve("a", 1s, start), start);
}
