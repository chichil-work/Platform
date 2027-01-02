#include "CatalogPages.hpp"
#include "ConsoleInput.hpp"
#include <platform/client/Catalog.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using platform::client::buildCatalog;
using platform::client::CatalogItem;
using platform::client::CatalogPages;
using platform::client::findInCatalog;
using platform::client::UsageError;
using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::kernel::PlatformModule;
using platform::kernel::RecordDescriptor;
using platform::kernel::Schema;
using platform::kernel::SchemaBuilder;

namespace {

std::vector<std::string> recordsOf(const std::vector<CatalogItem>& catalog) {
    std::vector<std::string> names;
    for (const CatalogItem& item : catalog) {
        names.push_back(item.record);
    }
    return names;
}

} // namespace

// Что видит пользователь, который не знает имён (D-133): доступное, по разделам и алфавиту, с
// поиском.
TEST(Catalog, ShowsReadableRecords) {
    using Names = std::vector<std::string>;
    SchemaBuilder builder;
    addModule(builder, PlatformModule());
    builder.addModule({"trade", {"platform"}, "Торговля"});
    builder.addModule({"extra", {"platform"}});
    const auto add = [&builder](const std::string& module, const std::string& name,
                                const std::string& title) {
        RecordDescriptor record{name, FieldSet({{"title", FieldType::string(100)}})};
        record.title = title;
        builder.addRecord(module, std::move(record));
    };
    add("extra", "extra_note", "");
    add("trade", "trade_unit", "единицы измерения, ЁЯ");
    add("trade", "trade_product", "Товары");
    add("trade", "trade_receipt", "Поступления");
    const Schema schema = std::move(builder).build();

    const std::vector<CatalogItem> all = buildCatalog(schema, {.all = true});
    EXPECT_EQ(recordsOf(all), (Names{"trade_unit", "trade_receipt", "trade_product", "extra_note",
                                     "platform_user", "platform_role"}));
    EXPECT_EQ(all[0].section, "Торговля");
    EXPECT_EQ(all[1].title, "Поступления");
    // Названий нет - видны имена.
    EXPECT_EQ(all[3].section, "extra");
    EXPECT_EQ(all[3].title, "extra_note");
    EXPECT_EQ(recordsOf(buildCatalog(schema, {.records = {{"trade_unit"}}})), Names{"trade_unit"});
    EXPECT_TRUE(buildCatalog(schema, {}).empty());

    EXPECT_EQ(recordsOf(findInCatalog(all, "тОВ")), Names{"trade_product"});
    EXPECT_EQ(recordsOf(findInCatalog(all, "ИЗМЕРЕНИЯ, ёя")), Names{"trade_unit"});
    EXPECT_EQ(recordsOf(findInCatalog(all, "_UNIT")), Names{"trade_unit"});
    EXPECT_EQ(recordsOf(findInCatalog(all, "торговля")),
              (Names{"trade_unit", "trade_receipt", "trade_product"}));
    EXPECT_TRUE(findInCatalog(all, "склад").empty());
    EXPECT_EQ(findInCatalog(all, "").size(), all.size());
}

// Картотек могут быть тысячи: на экран они попадают частями, номера действуют только показанные.
TEST(Catalog, PrintsInParts) {
    std::vector<CatalogItem> items;
    for (std::size_t i = 1; i <= 3000; ++i) {
        const std::string number = std::to_string(i);
        items.push_back({i <= 25 ? "Торговля" : "Учёт", "Картотека " + number, "many_" + number});
    }
    CatalogPages pages(std::move(items));
    const auto next = [&pages] {
        std::ostringstream output;
        pages.printNext(output);
        return output.str();
    };
    EXPECT_THROW(pages.record("1"), UsageError);
    const std::string first = next();
    EXPECT_EQ(first.rfind("Разделы: Торговля - 25, Учёт - 2975. ", 0), 0U) << first;
    EXPECT_NE(first.find("\nТорговля\n   1. Картотека 1   many_1\n"), std::string::npos) << first;
    EXPECT_NE(first.find("\n  20. Картотека 20  many_20\n"), std::string::npos) << first;
    EXPECT_EQ(first.find("many_21"), std::string::npos) << first;
    EXPECT_NE(first.find("Показано 20 из 3000. Дальше - more"), std::string::npos) << first;
    EXPECT_EQ(pages.record("20"), "many_20");
    EXPECT_THROW(pages.record("21"), UsageError);
    // Раздел назван и в начале части, и там, где сменился.
    const std::string second = next();
    EXPECT_EQ(second.rfind("Торговля\n  21. ", 0), 0U) << second;
    EXPECT_NE(second.find("\nУчёт\n  26. "), std::string::npos) << second;
    EXPECT_EQ(pages.record("40"), "many_40");

    CatalogPages small({{"Учёт", "many_1", "many_1"}});
    std::ostringstream output;
    small.printNext(output);
    EXPECT_EQ(output.str(), "Учёт\n  1. many_1\nОткрыть - list НОМЕР, новая запись - new НОМЕР\n");
    EXPECT_THROW(small.printNext(output), UsageError);
}
