#include "TestSchema.hpp"
#include <platform/storage/StorageError.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace platform::storage;
using platform::storage::test::makeTestSchema;

namespace {

TableDefinition tableNamed(const std::string& name) {
    for (const TableDefinition& table : describeTables(makeTestSchema())) {
        if (table.name == name) {
            return table;
        }
    }
    throw std::runtime_error("нет таблицы " + name);
}

ColumnDefinition columnNamed(const TableDefinition& table, const std::string& name) {
    for (const ColumnDefinition& column : table.columns) {
        if (column.name == name) {
            return column;
        }
    }
    throw std::runtime_error("нет колонки " + name);
}

std::vector<std::string> columnNames(const TableDefinition& table) {
    std::vector<std::string> names;
    for (const ColumnDefinition& column : table.columns) {
        names.push_back(column.name);
    }
    return names;
}

using Names = std::vector<std::string>;

} // namespace

TEST(TableDefinition, DescribesSchema) {
    {
        SCOPED_TRACE("список таблиц");
        Names names;
        for (const TableDefinition& table : describeTables(makeTestSchema())) {
            names.push_back(table.name);
        }
        EXPECT_EQ(names,
                  (Names{"platform_user", "platform_user__roles", "platform_role",
                         "platform_role__rights", "trade_product", "trade_unit", "trade_receipt",
                         "trade_receipt__lines", "platform_change", "platform_change_value"}));
    }
    {
        SCOPED_TRACE("колонки Record");
        const TableDefinition unit = tableNamed("trade_unit");
        EXPECT_EQ(columnNames(unit), (Names{"id", "version", "deleted", "created_by", "created_at",
                                            "updated_by", "updated_at", "title"}));
        EXPECT_TRUE(columnNamed(unit, "id").primaryKey);
        EXPECT_TRUE(columnNamed(unit, "created_by").notNull);
        EXPECT_EQ(columnNamed(unit, "created_by").reference, ColumnReference{"platform_user"});
        // Индекс списка по умолчанию - у каждого Record (D-102).
        EXPECT_TRUE(columnNamed(unit, "created_at").sorted);
        EXPECT_FALSE(columnNamed(unit, "updated_at").sorted);
        // Обязательное поле Record в БД может быть пустым: его проверяет validate().
        EXPECT_FALSE(columnNamed(unit, "title").notNull);
    }
    {
        SCOPED_TRACE("колонки табличной части");
        const TableDefinition lines = tableNamed("trade_receipt__lines");
        EXPECT_EQ(columnNames(lines), (Names{"id", "record_id", "line_number", "product"}));
        const ColumnDefinition owner = columnNamed(lines, "record_id");
        EXPECT_EQ(owner.reference, (ColumnReference{"trade_receipt", true}));
        EXPECT_TRUE(owner.indexed);
        EXPECT_TRUE(owner.notNull);
    }
    {
        SCOPED_TRACE("типы полей");
        const TableDefinition product = tableNamed("trade_product");
        EXPECT_EQ(columnNamed(product, "title").type, (ColumnType{ColumnKind::String, 0, 0, 100}));
        EXPECT_EQ(columnNamed(product, "note").type, ColumnType{ColumnKind::Text});
        EXPECT_EQ(columnNamed(product, "price").type, (ColumnType{ColumnKind::Decimal, 15, 2}));
        EXPECT_EQ(columnNamed(product, "stock").type, ColumnType{ColumnKind::Integer});
        EXPECT_EQ(columnNamed(product, "active").type, ColumnType{ColumnKind::Boolean});
        EXPECT_EQ(columnNamed(product, "expires").type, ColumnType{ColumnKind::Date});
        EXPECT_EQ(columnNamed(product, "checked").type, ColumnType{ColumnKind::DateTime});
        EXPECT_EQ(columnNamed(product, "acme_discount").type,
                  (ColumnType{ColumnKind::Decimal, 5, 2}));

        const ColumnDefinition unit = columnNamed(product, "unit");
        EXPECT_EQ(unit.type, ColumnType{ColumnKind::Uuid});
        EXPECT_EQ(unit.reference, ColumnReference{"trade_unit"});
        EXPECT_TRUE(unit.indexed);
        EXPECT_TRUE(columnNamed(product, "price").sorted);
        EXPECT_FALSE(columnNamed(product, "title").sorted);
    }
    {
        SCOPED_TRACE("без модуля platform");
        platform::kernel::SchemaBuilder builder;
        builder.addModule({"trade", {}});
        builder.addRecord("trade", {"trade_unit", platform::kernel::FieldSet()});
        const auto schema = std::move(builder).build();
        EXPECT_THROW(describeTables(schema), StorageError);
    }
}
