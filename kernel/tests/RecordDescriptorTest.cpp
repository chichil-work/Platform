#include <platform/kernel/Error.hpp>
#include <platform/kernel/RecordDescriptor.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::kernel::isValidName;
using platform::kernel::KernelError;

TEST(FieldSet, ChecksNames) {
    {
        SCOPED_TRACE("верные");
        for (const std::string& name : {std::string("a"), std::string("trade_product"),
                                        std::string("line2"), std::string(63, 'a')}) {
            EXPECT_TRUE(isValidName(name)) << name;
        }
    }
    {
        SCOPED_TRACE("неверные");
        const std::vector<std::string> invalid = {
            "",           "Title",      "название",           "2line", "_title",
            "unit price", "unit-price", std::string(64, 'a'), "a__b",  "a_b__",
        };
        for (const std::string& name : invalid) {
            EXPECT_FALSE(isValidName(name)) << name;
        }
    }
    {
        SCOPED_TRACE("поле с занятым, неверным или служебным именем не добавляется");
        FieldSet fields({{"title", FieldType::string(100), true}});
        const std::vector<std::string> rejected = {
            "title",      "",           "Title",      "id",         "version",   "deleted",
            "created_by", "created_at", "updated_by", "updated_at", "record_id", "line_number",
        };
        for (const std::string& name : rejected) {
            EXPECT_THROW(fields.add({name, FieldType::integer()}), KernelError) << name;
        }
        EXPECT_EQ(fields.size(), 1U);
        EXPECT_THROW(FieldSet({{"price", FieldType::integer()}, {"price", FieldType::integer()}}),
                     KernelError);
    }
}
