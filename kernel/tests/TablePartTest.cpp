#include "TestSchema.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/Record.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <vector>

using namespace platform::kernel;
using platform::kernel::test::makeTestSchema;
using platform::kernel::test::Receipt;
using platform::kernel::test::testAudit;

namespace {

// Сохранённое поступление, в строках количество 1, 2, 3.
Record loadedReceipt() {
    RecordSnapshot snapshot;
    snapshot.record = Receipt::kRecordName;
    snapshot.id = Uuid::generateV7();
    snapshot.version = 1;
    snapshot.audit = testAudit();
    TablePartSnapshot lines{"lines"};
    for (int quantity = 1; quantity <= 3; ++quantity) {
        lines.rows.push_back({Uuid::generateV7(), {{"quantity", Decimal(quantity)}}});
    }
    snapshot.tableParts.push_back(lines);
    return Record::fromSnapshot(makeTestSchema().get(Receipt::kRecordName), snapshot);
}

std::vector<std::string> quantities(const TablePart& part) {
    std::vector<std::string> result;
    for (const Row& row : part.rows()) {
        const auto quantity = row.get(Receipt::Line::kQuantity);
        result.push_back(quantity ? quantity->toString() : "");
    }
    return result;
}

using Texts = std::vector<std::string>;

} // namespace

TEST(TablePart, ChangesRows) {
    {
        SCOPED_TRACE("добавление и поиск");
        Record receipt = Record::create(makeTestSchema().get(Receipt::kRecordName));
        TablePart& lines = receipt.tablePart("lines");
        EXPECT_EQ(lines.name(), "lines");
        EXPECT_EQ(lines.size(), 0U);

        const Uuid first = lines.addRow().id();
        const Uuid second = Uuid::generateV7();
        EXPECT_EQ(lines.addRow(second).id(), second);
        EXPECT_FALSE(first.isNil());
        ASSERT_EQ(lines.size(), 2U);
        EXPECT_EQ(lines.rows()[0].id(), first);
        EXPECT_EQ(lines.rows()[1].id(), second);

        ASSERT_NE(lines.findRow(second), nullptr);
        EXPECT_EQ(lines.findRow(second)->id(), second);
        EXPECT_EQ(lines.findRow(Uuid::generateV7()), nullptr);
    }
    {
        SCOPED_TRACE("перестановка");
        Record receipt = loadedReceipt();
        TablePart& lines = receipt.tablePart("lines");
        const Uuid first = lines.rows()[0].id();

        lines.moveRow(first, 2);
        EXPECT_EQ(quantities(lines), (Texts{"2", "3", "1"}));
        EXPECT_TRUE(receipt.isModified());
        lines.moveRow(first, 1);
        EXPECT_EQ(quantities(lines), (Texts{"2", "1", "3"}));
        lines.moveRow(first, 1);
        EXPECT_EQ(quantities(lines), (Texts{"2", "1", "3"}));
        lines.moveRow(first, 0);
        EXPECT_EQ(quantities(lines), (Texts{"1", "2", "3"}));
        EXPECT_FALSE(receipt.isModified());
    }
    {
        SCOPED_TRACE("удаление");
        Record receipt = loadedReceipt();
        TablePart& lines = receipt.tablePart("lines");
        // id лежит внутри удаляемой строки: ссылка не должна мешать удалению.
        lines.removeRow(lines.rows()[1].id());
        EXPECT_EQ(quantities(lines), (Texts{"1", "3"}));
        EXPECT_TRUE(receipt.isModified());
    }
}

TEST(TablePart, RejectsInvalidOperations) {
    Record receipt = loadedReceipt();
    TablePart& lines = receipt.tablePart("lines");
    const Uuid existing = lines.rows()[0].id();
    const Uuid unknown = Uuid::generateV7();

    EXPECT_THROW(receipt.tablePart("services"), KernelError);
    EXPECT_THROW(lines.addRow(Uuid{}), KernelError);
    EXPECT_THROW(lines.addRow(existing), KernelError);
    EXPECT_THROW(lines.removeRow(unknown), KernelError);
    EXPECT_THROW(lines.moveRow(unknown, 0), KernelError);
    EXPECT_THROW(lines.moveRow(existing, 3), KernelError);
    EXPECT_THROW(lines.findRow(existing)->set("weight", Decimal(1)), KernelError);
    EXPECT_FALSE(receipt.isModified());
}

TEST(TablePart, RevertedRowChangesAreNotAModification) {
    {
        SCOPED_TRACE("строка добавлена и удалена");
        Record receipt = loadedReceipt();
        TablePart& lines = receipt.tablePart("lines");
        const Uuid added = lines.addRow().id();
        EXPECT_TRUE(receipt.isModified());
        lines.removeRow(added);
        EXPECT_FALSE(receipt.isModified());
    }
    {
        SCOPED_TRACE("строка удалена и возвращена");
        Record receipt = loadedReceipt();
        TablePart& lines = receipt.tablePart("lines");
        const Uuid last = lines.rows()[2].id();
        lines.removeRow(last);

        Row& returned = lines.addRow(last);
        EXPECT_TRUE(isNull(returned.get("quantity")));
        EXPECT_TRUE(receipt.isModified());
        returned.set(Receipt::Line::kQuantity, Decimal(3));
        EXPECT_FALSE(receipt.isModified());
    }
    {
        SCOPED_TRACE("поле строки");
        Record receipt = loadedReceipt();
        Row* row = receipt.tablePart("lines").findRow(receipt.tablePart("lines").rows()[1].id());
        ASSERT_NE(row, nullptr);
        row->set(Receipt::Line::kQuantity, Decimal(20));
        EXPECT_TRUE(receipt.isModified());
        row->set(Receipt::Line::kQuantity, Decimal(2));
        EXPECT_FALSE(receipt.isModified());
    }
}
