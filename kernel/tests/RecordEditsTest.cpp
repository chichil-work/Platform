#include "TestSchema.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/RecordEdits.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace platform::kernel;
using platform::kernel::test::makeTestSchema;
using platform::kernel::test::Product;
using platform::kernel::test::Receipt;
using platform::kernel::test::stamp;
using platform::kernel::test::testAudit;

namespace {

std::shared_ptr<const RecordDescriptor> descriptorOf(std::string_view name) {
    return makeTestSchema().get(name);
}

RecordSnapshot emptySnapshot(std::string_view name) {
    RecordSnapshot snapshot;
    snapshot.record = name;
    snapshot.id = Uuid::generateV7();
    snapshot.version = 1;
    snapshot.audit = testAudit();
    return snapshot;
}

// Товар "Болт", цена 10.50.
Record loadedProduct() {
    RecordSnapshot snapshot = emptySnapshot(Product::kRecordName);
    snapshot.fields = {{"title", std::string("Болт")}, {"price", Decimal(1050, 2)}};
    return Record::fromSnapshot(descriptorOf(Product::kRecordName), snapshot);
}

// Поступление со строками A, B, C: количество 1, 2, 3, товар пустой.
Record loadedReceipt() {
    RecordSnapshot snapshot = emptySnapshot(Receipt::kRecordName);
    snapshot.fields = {{"date", Date{}}};
    TablePartSnapshot lines{"lines"};
    for (int quantity = 1; quantity <= 3; ++quantity) {
        lines.rows.push_back({Uuid::generateV7(), {{"quantity", Decimal(quantity)}}});
    }
    snapshot.tableParts.push_back(lines);
    return Record::fromSnapshot(descriptorOf(Receipt::kRecordName), snapshot);
}

// Версия 2: изменения record сохранены на сервере.
RecordSnapshot saved(Record record) {
    record.acceptChanges(stamp(2));
    return record.toSnapshot();
}

std::vector<Uuid> rowIds(const Record& receipt) {
    std::vector<Uuid> ids;
    for (const Row& row : receipt.tablePart(Receipt::kLines).rows()) {
        ids.push_back(row.id());
    }
    return ids;
}

Uuid addLine(Record& receipt, int quantity) {
    Row& row = receipt.tablePart(Receipt::kLines).addRow();
    row.set("quantity", Decimal(quantity));
    return row.id();
}

void setQuantity(Record& receipt, const Uuid& rowId, int quantity) {
    receipt.tablePart(Receipt::kLines).findRow(rowId)->set("quantity", Decimal(quantity));
}

Value quantityAt(const Record& receipt, std::size_t index) {
    return receipt.tablePart(Receipt::kLines).rows().at(index).get("quantity");
}

} // namespace

TEST(RecordEdits, FieldEditsAreCarriedOverOrClash) {
    {
        SCOPED_TRACE("разные поля");
        const auto descriptor = descriptorOf(Product::kRecordName);
        const Record original = loadedProduct();
        Record mine = original;
        mine.set(Product::kTitle, "Гайка");
        mine.setDeleted(true);
        Record server = original;
        server.set(Product::kPrice, Decimal(12));
        const RecordSnapshot theirs = saved(server);

        const std::vector<RecordEdit> edits =
            compareEdits(descriptor, original.toSnapshot(), mine.collectChanges(), theirs);
        const std::vector<RecordEdit> expected = {
            {.kind = RecordEditKind::DeletionMark, .base = false, .mine = true, .theirs = false},
            {.kind = RecordEditKind::Field,
             .field = "title",
             .base = std::string("Болт"),
             .mine = std::string("Гайка"),
             .theirs = std::string("Болт")},
        };
        EXPECT_EQ(edits, expected);

        const Record merged = applyEdits(descriptor, theirs, edits);
        EXPECT_EQ(merged.get("title"), Value(std::string("Гайка")));
        EXPECT_EQ(merged.get("price"), Value(Decimal(12)));
        EXPECT_TRUE(merged.isDeleted());
        const ChangeSet changes = merged.collectChanges();
        EXPECT_EQ(changes.baseVersion, 2);
        EXPECT_EQ(changes.fields, (std::vector<FieldValue>{{"title", std::string("Гайка")}}));
    }
    {
        SCOPED_TRACE("одно поле");
        const auto descriptor = descriptorOf(Product::kRecordName);
        const Record original = loadedProduct();
        Record mine = original;
        mine.set(Product::kTitle, "Гайка");
        Record server = original;
        {
            SCOPED_TRACE("значения разные");
            Record cleared = mine;
            cleared.set(Product::kPrice, std::nullopt);
            server.set(Product::kTitle, "Шайба");
            server.set(Product::kPrice, Decimal(12));
            const RecordSnapshot theirs = saved(server);

            const std::vector<RecordEdit> edits =
                compareEdits(descriptor, original.toSnapshot(), cleared.collectChanges(), theirs);
            const std::vector<RecordEdit> expected = {
                {.kind = RecordEditKind::Field,
                 .clash = true,
                 .field = "title",
                 .base = std::string("Болт"),
                 .mine = std::string("Гайка"),
                 .theirs = std::string("Шайба")},
                {.kind = RecordEditKind::Field,
                 .clash = true,
                 .field = "price",
                 .base = Decimal(1050, 2),
                 .theirs = Decimal(12)},
            };
            ASSERT_EQ(edits, expected);

            const Record untouched = applyEdits(descriptor, theirs, {});
            EXPECT_EQ(untouched.toSnapshot(), theirs);
            EXPECT_FALSE(untouched.isModified());

            const Record merged = applyEdits(descriptor, theirs, {edits[0]});
            EXPECT_EQ(merged.get("title"), Value(std::string("Гайка")));
            EXPECT_EQ(merged.get("price"), Value(Decimal(12)));
        }
        {
            SCOPED_TRACE("значения одинаковые");
            server = original;
            server.set(Product::kTitle, "Гайка");
            EXPECT_TRUE(compareEdits(descriptor, original.toSnapshot(), mine.collectChanges(),
                                     saved(server))
                            .empty());
        }
    }
}

TEST(RecordEdits, RowEditsAreCarriedOverOrClash) {
    {
        SCOPED_TRACE("разные строки");
        const auto descriptor = descriptorOf(Receipt::kRecordName);
        const Record original = loadedReceipt();
        const std::vector<Uuid> ids = rowIds(original);
        Record mine = original;
        setQuantity(mine, ids[0], 10);
        mine.tablePart("lines").removeRow(ids[1]);
        const Uuid added = addLine(mine, 4);

        Record server = original;
        const Uuid product = Uuid::generateV7();
        server.tablePart("lines").findRow(ids[0])->set("product", product);
        setQuantity(server, ids[2], 30);
        const Uuid addedByOther = addLine(server, 5);
        const RecordSnapshot theirs = saved(server);

        const std::vector<RecordEdit> edits =
            compareEdits(descriptor, original.toSnapshot(), mine.collectChanges(), theirs);
        const std::vector<RecordEdit> expected = {
            {.kind = RecordEditKind::Field,
             .part = "lines",
             .rowId = ids[0],
             .field = "quantity",
             .base = Decimal(1),
             .mine = Decimal(10),
             .theirs = Decimal(1)},
            {.kind = RecordEditKind::RowAdded,
             .part = "lines",
             .rowId = added,
             .row = {{"quantity", Decimal(4)}}},
            {.kind = RecordEditKind::RowRemoved,
             .part = "lines",
             .rowId = ids[1],
             .row = {{"quantity", Decimal(2)}}},
        };
        EXPECT_EQ(edits, expected);

        const Record merged = applyEdits(descriptor, theirs, edits);
        ASSERT_EQ(rowIds(merged), (std::vector<Uuid>{ids[0], ids[2], addedByOther, added}));
        EXPECT_EQ(merged.tablePart("lines").rows()[0].get("product"), Value(product));
        EXPECT_EQ(quantityAt(merged, 0), Value(Decimal(10)));
        EXPECT_EQ(quantityAt(merged, 1), Value(Decimal(30)));
        EXPECT_EQ(quantityAt(merged, 2), Value(Decimal(5)));
        EXPECT_EQ(quantityAt(merged, 3), Value(Decimal(4)));
    }
    {
        SCOPED_TRACE("одни и те же строки");
        const auto descriptor = descriptorOf(Receipt::kRecordName);
        const Record original = loadedReceipt();
        const std::vector<Uuid> ids = rowIds(original);
        Record mine = original;
        setQuantity(mine, ids[0], 10);
        mine.tablePart("lines").removeRow(ids[1]);
        Record server = original;
        server.tablePart("lines").removeRow(ids[0]);
        setQuantity(server, ids[1], 20);
        const RecordSnapshot theirs = saved(server);

        const std::vector<RecordEdit> edits =
            compareEdits(descriptor, original.toSnapshot(), mine.collectChanges(), theirs);
        const std::vector<RecordEdit> expected = {
            {.kind = RecordEditKind::RowAdded,
             .clash = true,
             .part = "lines",
             .rowId = ids[0],
             .row = {{"quantity", Decimal(10)}}},
            {.kind = RecordEditKind::RowRemoved,
             .clash = true,
             .part = "lines",
             .rowId = ids[1],
             .row = {{"quantity", Decimal(20)}}},
        };
        EXPECT_EQ(edits, expected);

        const Record merged = applyEdits(descriptor, theirs, edits);
        ASSERT_EQ(rowIds(merged), (std::vector<Uuid>{ids[2], ids[0]}));
        EXPECT_EQ(quantityAt(merged, 1), Value(Decimal(10)));
    }
}

TEST(RecordEdits, RowOrderIsMineUnlessServerChangedIt) {
    const auto descriptor = descriptorOf(Receipt::kRecordName);
    const Record original = loadedReceipt();
    const std::vector<Uuid> ids = rowIds(original);
    Record moved = original;
    moved.tablePart("lines").moveRow(ids[2], 0);
    {
        SCOPED_TRACE("переставил только пользователь");
        Record server = original;
        const Uuid added = addLine(server, 4);
        const RecordSnapshot theirs = saved(server);
        const std::vector<RecordEdit> edits =
            compareEdits(descriptor, original.toSnapshot(), moved.collectChanges(), theirs);
        const std::vector<RecordEdit> expected = {
            {.kind = RecordEditKind::RowOrder, .part = "lines", .order = {ids[2], ids[0], ids[1]}},
        };
        EXPECT_EQ(edits, expected);
        EXPECT_EQ(rowIds(applyEdits(descriptor, theirs, edits)),
                  (std::vector<Uuid>{ids[2], ids[0], ids[1], added}));
    }
    {
        SCOPED_TRACE("переставили обе стороны");
        Record server = original;
        server.tablePart("lines").moveRow(ids[1], 0);
        EXPECT_TRUE(
            compareEdits(descriptor, original.toSnapshot(), moved.collectChanges(), saved(server))
                .empty());
    }
    {
        SCOPED_TRACE("новая строка первой - не перестановка");
        Record mine = original;
        const Uuid added = addLine(mine, 4);
        mine.tablePart("lines").moveRow(added, 0);
        const RecordSnapshot theirs = saved(original);
        const std::vector<RecordEdit> edits =
            compareEdits(descriptor, original.toSnapshot(), mine.collectChanges(), theirs);
        const std::vector<RecordEdit> expected = {
            {.kind = RecordEditKind::RowAdded,
             .part = "lines",
             .rowId = added,
             .row = {{"quantity", Decimal(4)}}},
        };
        EXPECT_EQ(edits, expected);
        EXPECT_EQ(rowIds(applyEdits(descriptor, theirs, edits)),
                  (std::vector<Uuid>{ids[0], ids[1], ids[2], added}));
    }
}

TEST(RecordEdits, RejectsMismatchedInput) {
    const auto descriptor = descriptorOf(Receipt::kRecordName);
    const Record original = loadedReceipt();
    const RecordSnapshot base = original.toSnapshot();
    const RecordSnapshot theirs = saved(original);
    const ChangeSet mine = original.collectChanges();
    EXPECT_NO_THROW(compareEdits(descriptor, base, mine, theirs));

    RecordSnapshot other = theirs;
    other.id = Uuid::generateV7();
    EXPECT_THROW(compareEdits(descriptor, base, mine, other), KernelError);

    ChangeSet wrongVersion = mine;
    wrongVersion.baseVersion = 2;
    EXPECT_THROW(compareEdits(descriptor, base, wrongVersion, theirs), KernelError);

    RecordSnapshot unsaved = base;
    unsaved.version = 0;
    EXPECT_THROW(compareEdits(descriptor, unsaved, mine, theirs), KernelError);

    const RecordEdit missingRow = {.kind = RecordEditKind::Field,
                                   .part = "lines",
                                   .rowId = Uuid::generateV7(),
                                   .field = "quantity",
                                   .mine = Decimal(1)};
    EXPECT_THROW(applyEdits(descriptor, theirs, {missingRow}), KernelError);
}
