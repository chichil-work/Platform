#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/protocol/Protocol.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using namespace platform::kernel;
using platform::protocol::schemaFingerprint;

namespace {

std::string fingerprint(std::vector<FieldDescriptor> fields, std::vector<FieldDescriptor> lines) {
    SchemaBuilder builder;
    builder.addModule({"trade", {}});
    builder.addRecord(
        "trade",
        {"trade_receipt", FieldSet(std::move(fields)), {{"lines", FieldSet(std::move(lines))}}});
    return schemaFingerprint(std::move(builder).build());
}

} // namespace

TEST(Protocol, FingerprintDependsOnlyOnRecordDescriptions) {
    const std::vector<FieldDescriptor> fields = {{"date", FieldType::date(), true},
                                                 {"note", FieldType::string(50)}};
    const std::vector<FieldDescriptor> lines = {{"quantity", FieldType::decimal(15, 3)}};
    const std::string expected = fingerprint(fields, lines);
    EXPECT_EQ(expected.size(), 32U);

    std::vector<FieldDescriptor> reversed = fields;
    std::reverse(reversed.begin(), reversed.end());
    EXPECT_EQ(fingerprint(reversed, lines), expected);

    const std::vector<std::vector<FieldDescriptor>> changedFields = {
        {{"date", FieldType::date(), true}},
        {{"date", FieldType::date()}, {"note", FieldType::string(50)}},
        {{"date", FieldType::date(), true}, {"note", FieldType::string(51)}},
        {{"date", FieldType::date(), true}, {"text", FieldType::string(50)}},
        {{.name = "date", .type = FieldType::date(), .required = true, .sortable = true},
         {"note", FieldType::string(50)}},
    };
    for (const std::vector<FieldDescriptor>& changed : changedFields) {
        EXPECT_NE(fingerprint(changed, lines), expected);
    }
    EXPECT_NE(fingerprint(fields, {{"quantity", FieldType::decimal(15, 2)}}), expected);
}
