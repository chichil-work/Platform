#include "ConsoleInput.hpp"

#include <platform/kernel/FieldType.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/kernel/Value.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using platform::client::fieldValue;
using platform::client::parseList;
using platform::client::UsageError;
using platform::client::words;
using platform::kernel::Comparison;
using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::kernel::ListQuery;
using platform::kernel::RecordDescriptor;
using platform::kernel::Schema;
using platform::kernel::SchemaBuilder;
using platform::kernel::Value;

// Как набранное в команде list становится запросом.
TEST(ConsoleInput, ParsesList) {
    SchemaBuilder builder;
    builder.addModule({"trade", {}});
    builder.addRecord("trade", {"trade_warehouse", FieldSet({{"title", FieldType::string(100)}})});
    RecordDescriptor receipt{"trade_receipt",
                             FieldSet({{"date", FieldType::date()},
                                       {"warehouse", FieldType::reference("trade_warehouse")},
                                       {"comment", FieldType::string(200)}})};
    receipt.listFields = {"date", "warehouse"};
    builder.addRecord("trade", std::move(receipt));
    const Schema schema = std::move(builder).build();
    const auto parse = [&schema](const std::string& line) {
        return parseList(words(line), schema);
    };
    const ListQuery usual = parse("list trade_receipt");
    EXPECT_EQ(usual.fields, (std::vector<std::string>{"date", "warehouse"}));
    EXPECT_EQ(usual.sort.field, "created_at");
    EXPECT_TRUE(usual.sort.descending);
    EXPECT_FALSE(usual.withDeleted);
    EXPECT_TRUE(usual.conditions.empty());

    const ListQuery query = parse("list trade_receipt date>2026-12-01 date<2026-12-31 "
                                  "comment~\"два слова\" comment!=а=б warehouse= warehouse!= "
                                  "sort:-date fields:date,comment rows:5 deleted");
    const std::vector<std::pair<std::string, Comparison>> expected = {
        {"date", Comparison::Greater},     {"date", Comparison::Less},
        {"comment", Comparison::Contains}, {"comment", Comparison::NotEqual},
        {"warehouse", Comparison::Empty},  {"warehouse", Comparison::NotEmpty},
    };
    ASSERT_EQ(query.conditions.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(query.conditions[i].field, expected[i].first);
        EXPECT_EQ(query.conditions[i].comparison, expected[i].second) << i;
    }
    EXPECT_EQ(query.conditions[2].value, Value(std::string("два слова")));
    EXPECT_EQ(query.conditions[3].value, Value(std::string("а=б")));
    EXPECT_EQ(query.sort.field, "date");
    EXPECT_TRUE(query.sort.descending);
    EXPECT_FALSE(parse("list trade_receipt sort:date").sort.descending);
    EXPECT_EQ(query.fields, (std::vector<std::string>{"date", "comment"}));
    EXPECT_EQ(query.limit, 5U);
    EXPECT_TRUE(query.withDeleted);

    for (const char* wrong :
         {"list", "list trade_receipt date", "list trade_receipt =1", "list trade_receipt date!1",
          "list trade_receipt date>", "list trade_receipt weight=1", "list trade_receipt rows:501",
          "list trade_receipt warehouse=Основной", "list trade_receipt created_at>вчера"}) {
        EXPECT_THROW(parse(wrong), UsageError) << wrong;
    }
    {
        SCOPED_TRACE("ошибка объясняет, что не так с полем");
        const auto answer = [](const std::function<void()>& action) -> std::string {
            try {
                action();
            } catch (const UsageError& error) {
                return error.what();
            }
            return "ошибки нет";
        };
        const FieldSet fields({{"unit", FieldType::reference("trade_unit")}});
        EXPECT_EQ(answer([&] { fieldValue(fields, "unit", "шт"); }),
                  "Полю unit не подходит \"шт\", нужно: id записи trade_unit");
        for (const char* name : {"id", "version", "created_at", "deleted"}) {
            const std::string text = answer([&] { fieldValue(fields, name, "1"); });
            EXPECT_NE(text.find("служебное"), std::string::npos) << text;
        }
        EXPECT_EQ(answer([&] { fieldValue(fields, "weight", "1"); }), "Нет поля weight");
        const std::string text = answer([&] { parse("list trade_receipt version="); });
        EXPECT_NE(text.find("служебное"), std::string::npos) << text;
        EXPECT_EQ(parse("list trade_receipt created_at>2026-12-25T00:00:00Z").conditions.size(),
                  1U);
    }
}
