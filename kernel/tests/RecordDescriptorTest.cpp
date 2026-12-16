#include <platform/kernel/Error.hpp>
#include <platform/kernel/RecordDescriptor.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::kernel::isValidName;
using platform::kernel::KernelError;
using platform::kernel::RecordDescriptor;

namespace {

FieldSet productFields() {
    return FieldSet({
        {"title", FieldType::string(100), true},
        {"price", FieldType::decimal(15, 2)},
        {"unit", FieldType::reference("trade_unit")},
    });
}

} // namespace

TEST(Names, AcceptsValidNames) {
    for (const std::string& name : {std::string("a"), std::string("trade_product"),
                                    std::string("line2"), std::string(63, 'a')}) {
        EXPECT_TRUE(isValidName(name)) << name;
    }
}

TEST(Names, RejectsInvalidNames) {
    const std::vector<std::string> invalid = {
        "",           "Title",      "название",           "2line", "_title",
        "unit price", "unit-price", std::string(64, 'a'), "a__b",  "a_b__",
    };
    for (const std::string& name : invalid) {
        EXPECT_FALSE(isValidName(name)) << name;
    }
}

TEST(FieldSet, KeepsOrderAndFindsFields) {
    const FieldSet fields = productFields();
    ASSERT_EQ(fields.size(), 3U);
    EXPECT_EQ(fields.all()[0].name, "title");
    EXPECT_EQ(fields.all()[1].name, "price");
    EXPECT_EQ(fields.all()[2].name, "unit");

    EXPECT_EQ(fields.indexOf("price"), 1U);
    const auto* title = fields.find("title");
    ASSERT_NE(title, nullptr);
    EXPECT_TRUE(title->required);
    EXPECT_EQ(title->type, FieldType::string(100));
}

TEST(FieldSet, UnknownFieldIsNotFound) {
    const FieldSet fields = productFields();
    EXPECT_FALSE(fields.indexOf("weight").has_value());
    EXPECT_EQ(fields.find("weight"), nullptr);
}

TEST(FieldSet, RejectsDuplicateInvalidAndReservedNames) {
    FieldSet fields = productFields();
    const std::vector<std::string> rejected = {
        "title",      "",           "Title",      "id",         "version",   "deleted",
        "created_by", "created_at", "updated_by", "updated_at", "record_id", "line_number",
    };
    for (const std::string& name : rejected) {
        EXPECT_THROW(fields.add({name, FieldType::integer()}), KernelError) << name;
    }
    EXPECT_EQ(fields.size(), 3U);

    EXPECT_THROW(FieldSet({{"price", FieldType::integer()}, {"price", FieldType::integer()}}),
                 KernelError);
}

TEST(RecordDescriptor, FindsTablePart) {
    const RecordDescriptor receipt{
        "trade_receipt",
        FieldSet({{"date", FieldType::date(), true}}),
        {{"lines", FieldSet({{"quantity", FieldType::decimal(15, 3), true}})}},
    };
    const auto* lines = receipt.findTablePart("lines");
    ASSERT_NE(lines, nullptr);
    EXPECT_NE(lines->fields.find("quantity"), nullptr);
    EXPECT_EQ(receipt.findTablePart("services"), nullptr);
}
