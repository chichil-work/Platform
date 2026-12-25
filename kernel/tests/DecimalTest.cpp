#include <platform/kernel/Decimal.hpp>
#include <platform/kernel/Error.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using platform::kernel::Decimal;
using platform::kernel::KernelError;

namespace {

constexpr std::int64_t kLargest = 999'999'999'999'999'999;

Decimal decimal(const std::string& text) {
    return Decimal::parse(text).value();
}

} // namespace

TEST(Decimal, KeepsOnlyValidValues) {
    {
        SCOPED_TRACE("свой текст");
        const std::vector<std::string> texts = {
            "0", "1.50", "-0.05", "-12", "999999999999999999", "-0.999999999999999999",
        };
        for (const std::string& text : texts) {
            const auto value = Decimal::parse(text);
            ASSERT_TRUE(value.has_value()) << text;
            EXPECT_EQ(value->toString(), text);
        }
    }
    EXPECT_EQ(Decimal{}, Decimal(0));
    EXPECT_EQ(Decimal{}.toString(), "0");
    {
        SCOPED_TRACE("минус ноль и нули впереди");
        EXPECT_EQ(decimal("-0").toString(), "0");
        EXPECT_EQ(decimal("0000000000000000000012.5").toString(), "12.5");
    }
    {
        SCOPED_TRACE("масштаб");
        EXPECT_EQ(Decimal(150, 2).toString(), "1.50");
        EXPECT_EQ(Decimal(-5, 2).toString(), "-0.05");
        EXPECT_EQ(Decimal(0, 2).toString(), "0.00");
    }
    {
        SCOPED_TRACE("неверный текст");
        const std::vector<std::string> invalid = {
            "",
            "-",
            ".",
            "+1",
            " 1",
            "1 ",
            "1,5",
            "1e3",
            ".5",
            "-.5",
            "5.",
            "1.2.3",
            "--1",
            "1.-5",
            "abc",
            "1234567890123456789",
            "123456789.0123456789",
            "0.0000000000000000001",
        };
        for (const std::string& text : invalid) {
            EXPECT_FALSE(Decimal::parse(text).has_value()) << text;
        }
    }
    {
        SCOPED_TRACE("конструктор");
        EXPECT_NO_THROW(static_cast<void>(Decimal(kLargest, 18)));
        EXPECT_THROW(static_cast<void>(Decimal(kLargest + 1)), KernelError);
        EXPECT_THROW(static_cast<void>(Decimal(-kLargest - 1)), KernelError);
        EXPECT_THROW(static_cast<void>(Decimal(std::numeric_limits<std::int64_t>::min())),
                     KernelError);
        EXPECT_THROW(static_cast<void>(Decimal(1, -1)), KernelError);
        EXPECT_THROW(static_cast<void>(Decimal(1, 19)), KernelError);
    }
}

TEST(Decimal, Calculates) {
    {
        SCOPED_TRACE("сравнение");
        EXPECT_EQ(decimal("1.5"), decimal("1.50"));
        EXPECT_NE(decimal("1.5"), decimal("1.51"));
        EXPECT_LT(decimal("-1.5"), decimal("-1.4"));
        EXPECT_LT(decimal("-0.5"), decimal("0.3"));
        EXPECT_LT(decimal("-2"), decimal("-1.999"));
        EXPECT_GT(Decimal(kLargest), decimal("0.000000000000000001"));
        EXPECT_LT(Decimal(-kLargest), decimal("-0.000000000000000001"));
    }
    {
        SCOPED_TRACE("сложение и вычитание");
        EXPECT_EQ(decimal("0.1") + decimal("0.2"), decimal("0.3"));
        EXPECT_EQ((decimal("1.5") + decimal("2.25")).toString(), "3.75");
        EXPECT_EQ((decimal("10") - decimal("0.01")).toString(), "9.99");
        EXPECT_EQ((decimal("1.50") - decimal("1.5")).toString(), "0.00");
        EXPECT_EQ((-decimal("1.50")).toString(), "-1.50");
    }
    {
        SCOPED_TRACE("переполнение суммы");
        EXPECT_THROW(static_cast<void>(Decimal(kLargest) + Decimal(1)), KernelError);
        EXPECT_THROW(static_cast<void>(Decimal(-kLargest) - Decimal(1)), KernelError);
        // Сумма по величине мала, но не хватает цифр для общего масштаба.
        EXPECT_THROW(static_cast<void>(Decimal(kLargest) - decimal("0.1")), KernelError);
    }
    {
        SCOPED_TRACE("округление половины - от нуля");
        EXPECT_EQ(decimal("2.5").rounded(0).toString(), "3");
        EXPECT_EQ(decimal("-2.5").rounded(0).toString(), "-3");
        EXPECT_EQ(decimal("2.4").rounded(0).toString(), "2");
        EXPECT_EQ(decimal("-2.4").rounded(0).toString(), "-2");
        EXPECT_EQ(decimal("1.005").rounded(2).toString(), "1.01");
        EXPECT_EQ(decimal("0.999999999999999999").rounded(0).toString(), "1");
    }
    {
        SCOPED_TRACE("округление до большего масштаба");
        EXPECT_EQ(decimal("1.5").rounded(3).toString(), "1.500");
        EXPECT_EQ(Decimal(0).rounded(18), Decimal(0));
        EXPECT_THROW(static_cast<void>(Decimal(kLargest).rounded(1)), KernelError);
        EXPECT_THROW(static_cast<void>(Decimal(1).rounded(-1)), KernelError);
        EXPECT_THROW(static_cast<void>(Decimal(1).rounded(19)), KernelError);
    }
}
