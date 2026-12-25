#include <platform/kernel/Error.hpp>
#include <platform/kernel/FieldType.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using platform::kernel::Date;
using platform::kernel::DateTime;
using platform::kernel::Decimal;
using platform::kernel::FieldKind;
using platform::kernel::FieldType;
using platform::kernel::isNull;
using platform::kernel::KernelError;
using platform::kernel::Uuid;
using platform::kernel::Value;

namespace {

bool accepts(const FieldType& type, const Value& value) {
    return !type.check(value).has_value();
}

Value decimal(const std::string& text) {
    return Decimal::parse(text).value();
}

// Каждый тип и подходящее ему значение.
std::vector<std::pair<FieldType, Value>> typesWithValues() {
    return {
        {FieldType::boolean(), true},
        {FieldType::integer(), std::int64_t{42}},
        {FieldType::decimal(10, 2), Decimal(150, 2)},
        {FieldType::string(50), std::string("Болт")},
        {FieldType::text(), std::string("Описание")},
        {FieldType::date(), Date{}},
        {FieldType::dateTime(), DateTime{}},
        {FieldType::reference("trade_unit"), Uuid::generateV7()},
    };
}

} // namespace

TEST(FieldType, AcceptsOnlyItsOwnValueType) {
    {
        SCOPED_TRACE("свой и чужие типы");
        const auto samples = typesWithValues();
        for (const auto& [type, ownValue] : samples) {
            for (const auto& [otherType, value] : samples) {
                const bool sameAlternative = ownValue.index() == value.index();
                EXPECT_EQ(accepts(type, value), sameAlternative)
                    << "тип " << static_cast<int>(type.kind()) << ", значение типа "
                    << static_cast<int>(otherType.kind());
            }
        }
    }
    {
        SCOPED_TRACE("пустое значение");
        EXPECT_TRUE(isNull(Value{}));
        EXPECT_FALSE(isNull(Value{false}));
        EXPECT_FALSE(isNull(Value{std::string{}}));
    }
    {
        SCOPED_TRACE("пустое подходит любому типу");
        for (const auto& [type, value] : typesWithValues()) {
            EXPECT_FALSE(isNull(value));
            EXPECT_TRUE(accepts(type, Value{}));
        }
    }
    EXPECT_FALSE(accepts(FieldType::reference("trade_unit"), Uuid{}));
}

TEST(FieldType, FactoriesCheckAndSetProperties) {
    {
        SCOPED_TRACE("свойства");
        EXPECT_EQ(FieldType::boolean().kind(), FieldKind::Boolean);
        EXPECT_EQ(FieldType::integer().kind(), FieldKind::Integer);
        EXPECT_EQ(FieldType::text().kind(), FieldKind::Text);
        EXPECT_EQ(FieldType::date().kind(), FieldKind::Date);
        EXPECT_EQ(FieldType::dateTime().kind(), FieldKind::DateTime);

        const FieldType number = FieldType::decimal(10, 2);
        EXPECT_EQ(number.kind(), FieldKind::Decimal);
        EXPECT_EQ(number.precision(), 10);
        EXPECT_EQ(number.scale(), 2);
        EXPECT_EQ(number.maxLength(), 0U);

        const FieldType string = FieldType::string(50);
        EXPECT_EQ(string.kind(), FieldKind::String);
        EXPECT_EQ(string.maxLength(), 50U);

        const FieldType reference = FieldType::reference("trade_unit");
        EXPECT_EQ(reference.kind(), FieldKind::Reference);
        EXPECT_EQ(reference.targetRecord(), "trade_unit");
    }
    {
        SCOPED_TRACE("сравнение с параметрами");
        EXPECT_EQ(FieldType::string(50), FieldType::string(50));
        EXPECT_NE(FieldType::string(50), FieldType::string(51));
        EXPECT_NE(FieldType::date(), FieldType::dateTime());
    }
    {
        SCOPED_TRACE("неверные параметры");
        EXPECT_THROW(FieldType::decimal(0, 0), KernelError);
        EXPECT_THROW(FieldType::decimal(19, 2), KernelError);
        EXPECT_THROW(FieldType::decimal(5, -1), KernelError);
        EXPECT_THROW(FieldType::decimal(5, 6), KernelError);
        EXPECT_THROW(FieldType::string(0), KernelError);
        EXPECT_THROW(FieldType::string(10'001), KernelError);
        EXPECT_THROW(FieldType::reference(""), KernelError);
        EXPECT_THROW(FieldType::reference("Trade Unit"), KernelError);
    }
}

TEST(FieldType, ChecksDecimalPrecisionAndScale) {
    const FieldType type = FieldType::decimal(5, 2);
    EXPECT_TRUE(accepts(type, decimal("999.99")));
    EXPECT_TRUE(accepts(type, decimal("-999.99")));
    EXPECT_TRUE(accepts(type, decimal("1.5")));
    EXPECT_TRUE(accepts(type, decimal("0")));
    EXPECT_FALSE(accepts(type, decimal("1000")));
    EXPECT_FALSE(accepts(type, decimal("1.234")));

    const FieldType fractionOnly = FieldType::decimal(2, 2);
    EXPECT_TRUE(accepts(fractionOnly, decimal("0.99")));
    EXPECT_FALSE(accepts(fractionOnly, decimal("1")));
}

TEST(FieldType, ChecksStrings) {
    {
        SCOPED_TRACE("длина в символах");
        const FieldType type = FieldType::string(3);
        EXPECT_TRUE(accepts(type, std::string{}));
        EXPECT_TRUE(accepts(type, std::string("абв")));
        EXPECT_FALSE(accepts(type, std::string("абвг")));
        // Символ вне базовой плоскости: 4 байта, один символ.
        EXPECT_TRUE(accepts(type, std::string("\xF0\x9F\x98\x80"
                                              "ab")));
        EXPECT_TRUE(accepts(FieldType::text(), std::string(20'000, 'a')));
    }
    {
        SCOPED_TRACE("неверный UTF-8 и нулевой байт");
        const std::vector<std::string> invalid = {
            std::string("a\0b", 3),
            "\x80",             // продолжение без начала
            "\xD0",             // обрезанный символ
            "\xD0\x41",         // неверное продолжение
            "\xC0\xAF",         // слишком длинная запись
            "\xE0\x80\xAF",     // слишком длинная запись
            "\xED\xA0\x80",     // суррогат
            "\xF4\x90\x80\x80", // больше U+10FFFF
            "\xFF",
        };
        for (const std::string& text : invalid) {
            EXPECT_FALSE(accepts(FieldType::string(50), text));
            EXPECT_FALSE(accepts(FieldType::text(), text));
        }
    }
}
