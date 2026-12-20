#include "TestDatabase.hpp"
#include "TestSchema.hpp"
#include <platform/storage/Reorganization.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/storage/TableRows.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

using namespace platform::storage;
using platform::storage::test::DatabaseTest;
using platform::storage::test::makeTestSchema;
using platform::storage::test::TemporaryDatabase;

namespace {

using Rows = std::vector<ValueRow>;

constexpr const char* kSystem = "'00000000-0000-8000-8000-000000000003'";
constexpr const char* kUnit = "'00000000-0000-7000-8000-000000000002'";
constexpr const char* kChange = "'00000000-0000-7000-8000-000000000003'";
constexpr const char* kBolt = "'00000000-0000-7000-8000-000000000011'";
// version, deleted, created_by, created_at, updated_by, updated_at.
constexpr const char* kAudit = "1, false, '00000000-0000-8000-8000-000000000003', now(), "
                               "'00000000-0000-8000-8000-000000000003', now()";
constexpr const char* kRecordColumns =
    "id, version, deleted, created_by, created_at, updated_by, updated_at";

void execute(Connection& connection, const std::string& sql) {
    connection.execute({sql});
}

TableDefinition tableNamed(const std::vector<TableDefinition>& tables, const std::string& name) {
    const auto isNamed = [&](const TableDefinition& table) { return table.name == name; };
    const auto found = std::find_if(tables.begin(), tables.end(), isNamed);
    if (found == tables.end()) {
        throw StorageError("Нет таблицы " + name);
    }
    return *found;
}

std::size_t columnIndex(const TableDefinition& table, const std::string& name) {
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        if (table.columns[i].name == name) {
            return i;
        }
    }
    throw StorageError("Нет колонки " + name);
}

// Все строки всех таблиц, частями по две строки.
std::map<std::string, Rows> allRows(Connection& connection) {
    const auto snapshot = connection.beginSnapshot();
    std::map<std::string, Rows> rows;
    for (const TableDefinition& table : snapshot->readTables()) {
        Rows& tableRows = rows[table.name];
        readTableRows(*snapshot, connection.dialect(), table, 2, [&](const Rows& part) {
            tableRows.insert(tableRows.end(), part.begin(), part.end());
        });
    }
    return rows;
}

class TableRowsTest : public DatabaseTest {};

} // namespace

// Копия базы через снимок: таблицы и строки со значениями всех типов совпадают, а реорганизации на
// копии нечего делать.
TEST_F(TableRowsTest, CopiesBaseThroughSnapshot) {
    const TemporaryDatabase source(server());
    const auto connection = source.connect();
    {
        const auto transaction = connection->begin();
        reorganize(*transaction, connection->dialect(), targetOf(makeTestSchema(), {}));
        transaction->commit();
    }
    const std::string audit = std::string(", ") + kAudit + ", ";
    execute(*connection, std::string("INSERT INTO platform_user (") + kRecordColumns +
                             ", name) VALUES (" + kSystem + audit + "'Система')");
    execute(*connection, std::string("INSERT INTO trade_unit (") + kRecordColumns +
                             ", title) VALUES (" + kUnit + audit + "'шт')");
    const std::string product = std::string("INSERT INTO trade_product (") + kRecordColumns +
                                ", title, note, price, stock, active, expires, checked, unit, "
                                "acme_discount) VALUES (";
    execute(*connection, product + kBolt + audit +
                             "'Болт', 'кавычки '' \" \\ и\nперевод строки', 12.50, -7, true, "
                             "'2026-12-31', '2026-12-16 10:20:30.123456', " +
                             kUnit + ", 0.05)");
    execute(*connection, product + "'00000000-0000-7000-8000-000000000012'" + audit +
                             "'Гайка', NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL)");
    execute(*connection, product + "'00000000-0000-7000-8000-000000000013'" + audit +
                             "'Шайба', '', 0, 0, false, '0001-01-01', "
                             "'9999-12-31 23:59:59.999999', NULL, -0.01)");
    execute(*connection, std::string("INSERT INTO platform_change VALUES (") + kChange +
                             ", 'trade_product', " + kBolt + ", 1, " + kChange + ", " + kSystem +
                             ", now())");

    const TemporaryDatabase copy(server());
    const auto copyConnection = copy.connect();
    std::vector<TableDefinition> tables;
    {
        const auto snapshot = connection->beginSnapshot();
        tables = snapshot->readTables();
        // Изменение после начала снимка в копию не попадёт.
        const auto other = source.connect();
        execute(*other, std::string("UPDATE trade_product SET title = 'Винт' WHERE id = ") + kBolt);

        const auto transaction = copyConnection->begin();
        for (const std::string& statement : copyConnection->dialect().createTables(tables)) {
            transaction->execute(statement);
        }
        for (const TableDefinition& table : tables) {
            readTableRows(*snapshot, connection->dialect(), table, 2, [&](const Rows& rows) {
                insertTableRows(*transaction, copyConnection->dialect(), table, rows);
            });
        }
        transaction->checkReferences();
        transaction->commit();
    }

    EXPECT_EQ(copyConnection->beginSnapshot()->readTables(), tables);
    const std::map<std::string, Rows> copied = allRows(*copyConnection);
    std::map<std::string, Rows> original = allRows(*connection);
    const TableDefinition products = tableNamed(tables, "trade_product");
    const std::size_t title = columnIndex(products, "title");
    Rows& originalProducts = original.at("trade_product");
    ASSERT_EQ(originalProducts.size(), 3U);
    EXPECT_EQ(originalProducts.at(0).at(title), platform::kernel::Value(std::string("Винт")));
    originalProducts.at(0).at(title) = std::string("Болт");
    EXPECT_EQ(copied, original);
    EXPECT_FALSE(copied.at("platform__module").empty());
    EXPECT_EQ(copied.at("platform_change").size(), 1U);

    {
        const auto transaction = copyConnection->begin();
        const ReorganizationReport report =
            reorganize(*transaction, copyConnection->dialect(), targetOf(makeTestSchema(), {}));
        EXPECT_TRUE(report.actions.empty());
        EXPECT_TRUE(report.losses.empty());
    }

    // Текст платформы переводится обратно в то же значение.
    for (const ValueRow& row : copied.at("trade_product")) {
        for (std::size_t i = 0; i < row.size(); ++i) {
            const ColumnKind kind = products.columns[i].type.kind;
            EXPECT_EQ(valueFromText(valueToText(row[i]), kind), row[i]) << products.columns[i].name;
        }
    }

    // Колонку типа, которого нет в платформе, не перенести.
    execute(*copyConnection, "CREATE TABLE odd (place point)");
    const std::vector<TableDefinition> withOdd = copyConnection->beginSnapshot()->readTables();
    EXPECT_THROW(requireKnownColumns(tableNamed(withOdd, "odd")), StorageError);
    EXPECT_THROW(valueFromText(std::string("(1,2)"), ColumnKind::Other), StorageError);
}
