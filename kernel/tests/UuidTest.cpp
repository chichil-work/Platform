#include <platform/kernel/Uuid.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

using platform::kernel::Uuid;

namespace {

std::int64_t millisecondsOf(const Uuid& uuid) {
    std::int64_t result = 0;
    for (std::size_t i = 0; i < 6; ++i) {
        result = result * 256 + uuid.bytes()[i];
    }
    return result;
}

} // namespace

TEST(Uuid, ParsesOnlyValidText) {
    {
        SCOPED_TRACE("свой текст");
        const std::string text = "0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a5b";
        const auto uuid = Uuid::parse(text);
        ASSERT_TRUE(uuid.has_value());
        EXPECT_FALSE(uuid->isNil());
        EXPECT_EQ(uuid->toString(), text);

        const Uuid generated = Uuid::generateV7();
        EXPECT_EQ(Uuid::parse(generated.toString()), generated);
    }
    {
        SCOPED_TRACE("нулевой");
        const Uuid uuid;
        EXPECT_TRUE(uuid.isNil());
        EXPECT_EQ(uuid.toString(), "00000000-0000-0000-0000-000000000000");
    }
    {
        SCOPED_TRACE("заглавные буквы");
        const auto lower = Uuid::parse("0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a5b");
        const auto upper = Uuid::parse("0190A1B2-C3D4-7E5F-8A9B-0C1D2E3F4A5B");
        ASSERT_TRUE(upper.has_value());
        EXPECT_EQ(upper, lower);
    }
    {
        SCOPED_TRACE("неверный текст");
        const std::vector<std::string> invalid = {
            "",
            "0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a5",   // короче на символ
            "0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a5b0", // длиннее на символ
            "0190a1b2c3d4-7e5f-8a9b-0c1d-2e3f4a5b0", // дефис не на месте, лишний символ
            "0190a1b-2c3d4-7e5f-8a9b-0c1d2e3f4a5b", // дефис не на месте
            "0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a5g", // не шестнадцатеричный символ
            "0190a1b2c3d47e5f8a9b0c1d2e3f4a5b",       // без дефисов
            "{0190a1b2-c3d4-7e5f-8a9b-0c1d2e3f4a5b}", // в скобках
        };
        for (const std::string& text : invalid) {
            EXPECT_FALSE(Uuid::parse(text).has_value()) << text;
        }
    }
}

TEST(Uuid, GeneratesIncreasingVersion7) {
    {
        SCOPED_TRACE("версия, вариант и время");
        const Uuid uuid = Uuid::generateV7();
        EXPECT_EQ(uuid.bytes()[6] >> 4, 7);
        EXPECT_EQ(uuid.bytes()[8] >> 6, 2);

        const std::int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::system_clock::now().time_since_epoch())
                                     .count();
        EXPECT_NEAR(static_cast<double>(millisecondsOf(uuid)), static_cast<double>(now), 1000.0);
    }
    {
        SCOPED_TRACE("каждый следующий больше");
        Uuid previous = Uuid::generateV7();
        for (int i = 0; i < 100'000; ++i) {
            const Uuid next = Uuid::generateV7();
            ASSERT_LT(previous, next);
            previous = next;
        }
    }
    {
        SCOPED_TRACE("разные потоки не повторяются");
        constexpr std::size_t kThreads = 8;
        constexpr std::size_t kPerThread = 10'000;

        std::vector<std::vector<Uuid>> results(kThreads);
        std::vector<std::thread> threads;
        for (std::vector<Uuid>& result : results) {
            threads.emplace_back([&result] {
                for (std::size_t i = 0; i < kPerThread; ++i) {
                    result.push_back(Uuid::generateV7());
                }
            });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }

        std::unordered_set<Uuid> unique;
        for (const std::vector<Uuid>& result : results) {
            unique.insert(result.begin(), result.end());
        }
        EXPECT_EQ(unique.size(), kThreads * kPerThread);
    }
}
