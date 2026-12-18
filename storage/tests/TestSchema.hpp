#pragma once

#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <utility>

namespace platform::storage::test {

// Базовый модуль trade со всеми типами полей и модуль заказчика acme.
inline kernel::Schema makeTestSchema() {
    using kernel::FieldSet;
    using kernel::FieldType;

    kernel::SchemaBuilder builder;
    kernel::addModule(builder, kernel::PlatformModule());
    builder.addModule({"trade", {"platform"}});
    // Ссылается на Record, который добавлен позже: порядок таблиц не должен иметь значения.
    builder.addRecord("trade", {"trade_product", FieldSet({
                                                     {"title", FieldType::string(100), true},
                                                     {"note", FieldType::text()},
                                                     {"price", FieldType::decimal(15, 2)},
                                                     {"stock", FieldType::integer()},
                                                     {"active", FieldType::boolean()},
                                                     {"expires", FieldType::date()},
                                                     {"checked", FieldType::dateTime()},
                                                     {"unit", FieldType::reference("trade_unit")},
                                                 })});
    builder.addRecord("trade", {"trade_unit", FieldSet({{"title", FieldType::string(50), true}})});
    builder.addRecord(
        "trade",
        {"trade_receipt",
         FieldSet({{"date", FieldType::date(), true}}),
         {{"lines", FieldSet({{"product", FieldType::reference("trade_product"), true}})}}});
    builder.addModule({"acme", {"trade"}});
    builder.extendRecord("acme", "trade_product", {{"acme_discount", FieldType::decimal(5, 2)}});
    return std::move(builder).build();
}

} // namespace platform::storage::test
