#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/FieldKey.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

// Общая схема для тестов: базовый модуль trade и модуль заказчика acme.
namespace platform::kernel::test {

struct Product {
    static constexpr std::string_view kRecordName = "trade_product";
    static constexpr FieldKey<std::string> kTitle{"title"};
    static constexpr FieldKey<Decimal> kPrice{"price"};
    static constexpr FieldKey<Uuid> kUnit{"unit"};
    static constexpr FieldKey<Decimal> kAcmeDiscount{"acme_discount"};
};

struct Receipt {
    static constexpr std::string_view kRecordName = "trade_receipt";
    static constexpr FieldKey<Date> kDate{"date"};

    static constexpr std::string_view kLines = "lines";
    struct Line {
        static constexpr FieldKey<Uuid> kProduct{"product"};
        static constexpr FieldKey<Decimal> kQuantity{"quantity"};
    };
};

// Сведения об авторе для сохранённой записи.
inline AuditInfo testAudit() {
    return {kAdministratorUserId, DateTime{}, kRegularUserId, DateTime{}};
}

// Запись сохранил Администратор.
inline SaveStamp stamp(std::int64_t version) {
    return {version, kAdministratorUserId, DateTime{}};
}

inline Schema makeTestSchema() {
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

    builder.addModule({"acme", {"trade"}});
    builder.extendRecord("acme", "trade_product", {{"acme_discount", FieldType::decimal(5, 2)}});
    return std::move(builder).build();
}

} // namespace platform::kernel::test
