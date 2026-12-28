#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/protocol/Protocol.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <string_view>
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

std::string hex(const std::string& bytes) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string text;
    for (const char symbol : bytes) {
        const auto byte = static_cast<unsigned char>(symbol);
        text += kDigits[byte / 16U];
        text += kDigits[byte % 16U];
    }
    return text;
}

} // namespace

TEST(Protocol, FingerprintDependsOnlyOnRecordDescriptions) {
    const std::vector<FieldDescriptor> fields = {{"date", FieldType::date(), true},
                                                 {"note", FieldType::string(50)}};
    const std::vector<FieldDescriptor> lines = {{"quantity", FieldType::decimal(15, 3)}};
    const std::string expected = fingerprint(fields, lines);
    // Одно и то же на любой ОС, иначе сервер не пустит клиента (D-064). Меняется, только если
    // меняется вид описания схемы.
    EXPECT_EQ(hex(expected), "6186edfa7049d5047b31bf5ac0d1824838733f302f4317d9d8814af8292ad67a");

    std::vector<FieldDescriptor> reversed = fields;
    std::reverse(reversed.begin(), reversed.end());
    EXPECT_EQ(fingerprint(reversed, lines), expected);
    // Смена названия не требует ни обновлять базу, ни менять клиент (D-135).
    std::vector<FieldDescriptor> titled = fields;
    titled.front().title = "Дата";
    EXPECT_EQ(fingerprint(titled, lines), expected);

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
