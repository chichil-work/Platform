#include <platform/kernel/Error.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::kernel::KernelError;
using platform::kernel::RecordDescriptor;
using platform::kernel::Schema;
using platform::kernel::SchemaBuilder;

namespace {

SchemaBuilder tradeOnly() {
    SchemaBuilder builder;
    builder.addModule({"trade", {}});
    builder.addRecord("trade", {"trade_unit", FieldSet({{"title", FieldType::string(50), true}})});
    builder.addRecord("trade", {"trade_product", FieldSet({
                                                     {"title", FieldType::string(100), true},
                                                     {"price", FieldType::decimal(15, 2)},
                                                     {"unit", FieldType::reference("trade_unit")},
                                                 })});
    builder.addRecord("trade",
                      {"trade_receipt",
                       FieldSet({{"date", FieldType::date(), true}}),
                       {{"lines", FieldSet({
                                      {"product", FieldType::reference("trade_product"), true},
                                      {"quantity", FieldType::decimal(15, 3), true},
                                  })}}});
    return builder;
}

SchemaBuilder tradeAndAcme() {
    SchemaBuilder builder = tradeOnly();
    builder.addModule({"acme", {"trade"}});
    return builder;
}

std::vector<std::string> fieldNames(const FieldSet& fields) {
    std::vector<std::string> names;
    for (const auto& field : fields.all()) {
        names.push_back(field.name);
    }
    return names;
}

// Действие бросает KernelError, в тексте которого названы модуль и имя.
template <typename Action>
void expectError(Action action, const std::string& module, const std::string& name) {
    try {
        action();
        ADD_FAILURE() << "нет ошибки: модуль " << module << ", имя " << name;
    } catch (const KernelError& error) {
        const std::string message = error.what();
        EXPECT_NE(message.find(module), std::string::npos) << message;
        EXPECT_NE(message.find(name), std::string::npos) << message;
    }
}

} // namespace

TEST(Schema, BuildsBaseAndExtensions) {
    {
        SCOPED_TRACE("только базовый модуль");
        const Schema schema = tradeOnly().build();
        ASSERT_EQ(schema.modules().size(), 1U);
        EXPECT_EQ(schema.modules()[0].name, "trade");
        EXPECT_EQ(schema.records().size(), 3U);

        const auto product = schema.get("trade_product");
        EXPECT_EQ(product->module, "trade");
        EXPECT_EQ(fieldNames(product->fields),
                  (std::vector<std::string>{"title", "price", "unit"}));
        for (const auto& field : product->fields.all()) {
            EXPECT_EQ(field.module, "trade") << field.name;
        }

        const auto receipt = schema.get("trade_receipt");
        const auto* lines = receipt->findTablePart("lines");
        ASSERT_NE(lines, nullptr);
        EXPECT_EQ(lines->module, "trade");
        EXPECT_EQ(fieldNames(lines->fields), (std::vector<std::string>{"product", "quantity"}));
        EXPECT_EQ(receipt->findTablePart("services"), nullptr);
    }
    {
        SCOPED_TRACE("поиск Record");
        const Schema schema = tradeOnly().build();
        EXPECT_NE(schema.find("trade_unit"), nullptr);
        EXPECT_EQ(schema.find("trade_order"), nullptr);
        EXPECT_THROW(static_cast<void>(schema.get("trade_order")), KernelError);
    }
    {
        SCOPED_TRACE("описание живёт дольше схемы");
        std::shared_ptr<const RecordDescriptor> unit;
        {
            const Schema schema = tradeOnly().build();
            unit = schema.get("trade_unit");
        }
        EXPECT_EQ(unit->name, "trade_unit");
        EXPECT_EQ(unit->fields.size(), 1U);
    }
    {
        SCOPED_TRACE("модуль заказчика");
        SchemaBuilder builder = tradeAndAcme();
        builder.extendRecord("acme", "trade_product",
                             {{"acme_discount", FieldType::decimal(5, 2)}});
        builder.addRecord("acme", {"acme_loyalty",
                                   FieldSet({{"product", FieldType::reference("trade_product")}})});
        builder.extendTablePart("acme", "trade_receipt", "lines",
                                {{"acme_batch", FieldType::string(30)}});
        builder.addTablePart("acme", "trade_receipt",
                             {"acme_bonuses", FieldSet({{"points", FieldType::integer(), true}})});
        const Schema schema = std::move(builder).build();

        const auto product = schema.get("trade_product");
        EXPECT_EQ(product->module, "trade");
        EXPECT_EQ(fieldNames(product->fields),
                  (std::vector<std::string>{"title", "price", "unit", "acme_discount"}));
        EXPECT_EQ(product->fields.find("acme_discount")->module, "acme");
        EXPECT_EQ(schema.get("acme_loyalty")->module, "acme");

        const auto receipt = schema.get("trade_receipt");
        const auto* lines = receipt->findTablePart("lines");
        ASSERT_NE(lines, nullptr);
        EXPECT_EQ(lines->module, "trade");
        EXPECT_EQ(fieldNames(lines->fields),
                  (std::vector<std::string>{"product", "quantity", "acme_batch"}));
        EXPECT_EQ(lines->fields.find("acme_batch")->module, "acme");

        const auto* bonuses = receipt->findTablePart("acme_bonuses");
        ASSERT_NE(bonuses, nullptr);
        EXPECT_EQ(bonuses->module, "acme");
        EXPECT_EQ(bonuses->fields.find("points")->module, "acme");
    }
    {
        SCOPED_TRACE("зависимость через другой модуль");
        SchemaBuilder builder = tradeOnly();
        builder.addModule({"retail", {"trade"}});
        builder.addModule({"acme", {"retail"}});
        builder.extendRecord("acme", "trade_product",
                             {{"acme_unit", FieldType::reference("trade_unit")}});
        const Schema schema = std::move(builder).build();
        const auto product = schema.get("trade_product");
        EXPECT_NE(product->fields.find("acme_unit"), nullptr);
    }
}

TEST(SchemaBuilder, ChecksModules) {
    SchemaBuilder builder = tradeOnly();
    expectError([&] { builder.addModule({"trade", {}}); }, "trade", "trade");
    expectError([&] { builder.addModule({"acme", {"retail"}}); }, "acme", "retail");
    expectError([&] { builder.addModule({"acme", {"acme"}}); }, "acme", "acme");
    for (const std::string& name : {std::string(), std::string("Acme"), std::string("acme_shop"),
                                    std::string("1acme"), std::string(17, 'a')}) {
        EXPECT_THROW(builder.addModule({name, {}}), KernelError) << name;
    }
    EXPECT_NO_THROW(builder.addModule({std::string(16, 'a'), {}}));
}

TEST(SchemaBuilder, RejectsUnknownTargetsAndDuplicates) {
    {
        SCOPED_TRACE("неизвестный Record или часть, повтор");
        SchemaBuilder builder = tradeAndAcme();
        expectError(
            [&] {
                builder.extendRecord("acme", "trade_order", {{"acme_note", FieldType::text()}});
            },
            "acme", "trade_order");
        expectError(
            [&] {
                builder.extendTablePart("acme", "trade_receipt", "services",
                                        {{"acme_note", FieldType::text()}});
            },
            "acme", "services");
        expectError([&] { builder.addTablePart("trade", "trade_receipt", {"lines", FieldSet()}); },
                    "trade", "lines");
        expectError(
            [&] { builder.extendRecord("trade", "trade_unit", {{"title", FieldType::text()}}); },
            "trade", "title");
    }
    {
        SCOPED_TRACE("неизвестный модуль");
        SchemaBuilder builder = tradeOnly();
        const std::vector<platform::kernel::FieldDescriptor> fields = {
            {"acme_note", FieldType::text()}};
        expectError([&] { builder.addRecord("acme", {"acme_loyalty", FieldSet()}); }, "acme",
                    "acme");
        expectError([&] { builder.extendRecord("acme", "trade_unit", fields); }, "acme", "acme");
        expectError([&] { builder.addTablePart("acme", "trade_unit", {"acme_list", FieldSet()}); },
                    "acme", "acme");
        expectError([&] { builder.extendTablePart("acme", "trade_receipt", "lines", fields); },
                    "acme", "acme");
    }
    {
        SCOPED_TRACE("после отказа схема прежняя");
        SchemaBuilder builder = tradeAndAcme();
        EXPECT_THROW(builder.extendRecord("acme", "trade_product",
                                          {{"acme_discount", FieldType::decimal(5, 2)},
                                           {"wrong", FieldType::integer()}}),
                     KernelError);
        const Schema schema = std::move(builder).build();
        const auto product = schema.get("trade_product");
        EXPECT_EQ(fieldNames(product->fields),
                  (std::vector<std::string>{"title", "price", "unit"}));
    }
}

TEST(SchemaBuilder, ChecksNames) {
    {
        SCOPED_TRACE("Record");
        SchemaBuilder builder = tradeAndAcme();
        for (const std::string& name :
             {std::string("loyalty"), std::string("trade_loyalty"), std::string("acme"),
              std::string("acme_"), std::string("acmeloyalty"), std::string("acme_Loyalty")}) {
            expectError([&] { builder.addRecord("acme", {name, FieldSet()}); }, "acme", name);
        }
        expectError([&] { builder.addRecord("trade", {"trade_unit", FieldSet()}); }, "trade",
                    "trade_unit");
    }
    {
        SCOPED_TRACE("табличная часть");
        SchemaBuilder builder = tradeOnly();
        const std::string prefix = "trade_unit__";
        const std::string longest(63 - prefix.size(), 'a');
        EXPECT_NO_THROW(builder.addTablePart("trade", "trade_unit", {longest, FieldSet()}));
        expectError(
            [&] { builder.addTablePart("trade", "trade_unit", {longest + "a", FieldSet()}); },
            "trade", longest + "a");
        // Так называются удалённые таблицы (D-050).
        for (const char* name : {"deleted", "deleted_2"}) {
            expectError([&] { builder.addTablePart("trade", "trade_unit", {name, FieldSet()}); },
                        "trade", name);
        }
        EXPECT_NO_THROW(builder.addTablePart("trade", "trade_unit", {"deleted_rows", FieldSet()}));
    }
    {
        SCOPED_TRACE("прежние имена (D-051)");
        SchemaBuilder builder = tradeAndAcme();
        EXPECT_NO_THROW(builder.addRecord(
            "trade",
            {.name = "trade_item",
             .fields = FieldSet(
                 {{.name = "cost", .type = FieldType::decimal(15, 2), .previousNames = {"price"}}}),
             .previousNames = {"trade_goods"}}));

        EXPECT_THROW(
            FieldSet({{"title", FieldType::text()},
                      {.name = "name", .type = FieldType::text(), .previousNames = {"title"}}}),
            KernelError);
        expectError(
            [&] {
                builder.addRecord(
                    "trade", {.name = "trade_order", .fields = {}, .previousNames = {"order"}});
            },
            "trade", "order");
        expectError(
            [&] {
                builder.addRecord(
                    "trade",
                    {.name = "trade_order", .fields = {}, .previousNames = {"trade_unit"}});
            },
            "trade", "trade_unit");
        expectError(
            [&] {
                builder.extendRecord("acme", "trade_product",
                                     {{.name = "acme_rate",
                                       .type = FieldType::integer(),
                                       .previousNames = {"rate"}}});
            },
            "acme", "rate");
    }
}

TEST(SchemaBuilder, LimitsOnlyForeignRecords) {
    {
        SCOPED_TRACE("нужен префикс");
        SchemaBuilder builder = tradeAndAcme();
        expectError(
            [&] {
                builder.extendRecord("acme", "trade_product", {{"discount", FieldType::integer()}});
            },
            "acme", "discount");
        expectError([&] { builder.addTablePart("acme", "trade_product", {"bonuses", FieldSet()}); },
                    "acme", "bonuses");
        expectError(
            [&] {
                builder.extendTablePart("acme", "trade_receipt", "lines",
                                        {{"batch", FieldType::integer()}});
            },
            "acme", "batch");
    }
    {
        SCOPED_TRACE("нужна зависимость от владельца Record");
        SchemaBuilder builder = tradeOnly();
        builder.addModule({"acme", {}});
        expectError(
            [&] { builder.extendRecord("acme", "trade_unit", {{"acme_note", FieldType::text()}}); },
            "acme", "trade_unit");
        expectError([&] { builder.addTablePart("acme", "trade_unit", {"acme_list", FieldSet()}); },
                    "acme", "trade_unit");
    }
    {
        SCOPED_TRACE("нужна зависимость от владельца табличной части");
        SchemaBuilder builder = tradeAndAcme();
        builder.addTablePart("acme", "trade_receipt", {"acme_bonuses", FieldSet()});
        builder.addModule({"retail", {"trade"}});
        expectError(
            [&] {
                builder.extendTablePart("retail", "trade_receipt", "acme_bonuses",
                                        {{"retail_note", FieldType::text()}});
            },
            "retail", "acme_bonuses");
    }
    {
        SCOPED_TRACE("обязательных полей нет");
        SchemaBuilder builder = tradeAndAcme();
        expectError(
            [&] {
                builder.extendRecord("acme", "trade_product",
                                     {{"acme_discount", FieldType::integer(), true}});
            },
            "acme", "acme_discount");
        expectError(
            [&] {
                builder.extendTablePart("acme", "trade_receipt", "lines",
                                        {{"acme_batch", FieldType::integer(), true}});
            },
            "acme", "acme_batch");
    }
    {
        SCOPED_TRACE("у своего Record ограничений нет");
        SchemaBuilder builder = tradeAndAcme();
        builder.extendRecord("trade", "trade_unit", {{"code", FieldType::string(10), true}});
        builder.addTablePart("trade", "trade_unit",
                             {"ratios", FieldSet({{"ratio", FieldType::decimal(10, 3), true}})});
        builder.extendTablePart("trade", "trade_unit", "ratios",
                                {{"note", FieldType::text(), true}});
        const Schema schema = std::move(builder).build();
        EXPECT_NE(schema.get("trade_unit")->fields.find("code"), nullptr);
    }
}

TEST(SchemaBuilder, ChecksReferences) {
    {
        SchemaBuilder builder = tradeOnly();
        builder.extendRecord("trade", "trade_unit",
                             {{"base", FieldType::reference("trade_missing")}});
        expectError([&] { static_cast<void>(std::move(builder).build()); }, "trade",
                    "trade_missing");
    }
    {
        // Базовый модуль не может ссылаться на модуль заказчика, в том числе из табличной части.
        SchemaBuilder builder = tradeAndAcme();
        builder.addRecord("acme", {"acme_loyalty", FieldSet()});
        builder.extendTablePart("trade", "trade_receipt", "lines",
                                {{"loyalty", FieldType::reference("acme_loyalty")}});
        expectError([&] { static_cast<void>(std::move(builder).build()); }, "trade",
                    "acme_loyalty");
    }
}

// Что объявлено для списков (D-097, D-102).
TEST(SchemaBuilder, ChecksLists) {
    using platform::kernel::FieldDescriptor;
    using platform::kernel::TablePartDescriptor;
    const auto build = [](RecordDescriptor record) {
        SchemaBuilder builder = tradeOnly();
        builder.addRecord("trade", std::move(record));
        static_cast<void>(std::move(builder).build());
    };
    const auto sortable = [](FieldType type) {
        return FieldDescriptor{.name = "value", .type = std::move(type), .sortable = true};
    };
    const FieldSet fields({{"title", FieldType::string(500)},
                           {"note", FieldType::text()},
                           {"unit", FieldType::reference("trade_unit")}});

    EXPECT_NO_THROW(build({.name = "trade_order",
                           .fields = fields,
                           .listFields = {"note", "unit", "title"},
                           .presentation = "title"}));
    EXPECT_NO_THROW(
        build({.name = "trade_order", .fields = FieldSet({sortable(FieldType::string(500))})}));
    for (const FieldType& type :
         {FieldType::string(501), FieldType::text(), FieldType::reference("trade_unit")}) {
        expectError([&] { build({.name = "trade_order", .fields = FieldSet({sortable(type)})}); },
                    "trade", "value");
    }
    const TablePartDescriptor lines{"lines", FieldSet({sortable(FieldType::integer())})};
    expectError([&] { build({.name = "trade_order", .fields = fields, .tableParts = {lines}}); },
                "trade", "value");
    for (const std::vector<std::string>& list :
         {std::vector<std::string>{"price"}, std::vector<std::string>{"title", "title"}}) {
        expectError([&] { build({.name = "trade_order", .fields = fields, .listFields = list}); },
                    "trade", list.back());
    }
    for (const char* name : {"price", "note", "unit"}) {
        expectError([&] { build({.name = "trade_order", .fields = fields, .presentation = name}); },
                    "trade", name);
    }

    // Представление по умолчанию - name или title, если поле годится (D-138).
    SchemaBuilder builder = tradeOnly();
    const FieldDescriptor title{"title", FieldType::string(50)};
    builder.addRecord("trade", {"trade_named", FieldSet({title, {"name", FieldType::string(50)}})});
    builder.addRecord("trade", {"trade_titled", FieldSet({title, {"name", FieldType::text()}})});
    builder.addRecord("trade", {"trade_dated", FieldSet({{"date", FieldType::date()}})});
    const Schema schema = std::move(builder).build();
    EXPECT_EQ(schema.get("trade_named")->presentation, "name");
    EXPECT_EQ(schema.get("trade_titled")->presentation, "title");
    EXPECT_EQ(schema.get("trade_dated")->presentation, "");
}
