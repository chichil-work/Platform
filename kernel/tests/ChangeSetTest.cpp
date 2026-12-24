#include "TestSchema.hpp"
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Error.hpp>
#include <platform/kernel/Record.hpp>

#include <gtest/gtest.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

using namespace platform::kernel;
using platform::kernel::test::makeTestSchema;
using platform::kernel::test::Product;
using platform::kernel::test::Receipt;
using platform::kernel::test::stamp;
using platform::kernel::test::testAudit;

namespace {

Record loadedProduct() {
    RecordSnapshot snapshot;
    snapshot.record = Product::kRecordName;
    snapshot.id = Uuid::generateV7();
    snapshot.version = 1;
    snapshot.audit = testAudit();
    snapshot.fields = {{"title", std::string("Болт")}, {"price", Decimal(1050, 2)}};
    return Record::fromSnapshot(makeTestSchema().get(Product::kRecordName), snapshot);
}

// Сохранённое поступление, в строках количество 1, 2, 3.
Record loadedReceipt() {
    RecordSnapshot snapshot;
    snapshot.record = Receipt::kRecordName;
    snapshot.id = Uuid::generateV7();
    snapshot.version = 1;
    snapshot.audit = testAudit();
    snapshot.fields = {{"date", Date{}}};
    TablePartSnapshot lines{"lines"};
    for (int quantity = 1; quantity <= 3; ++quantity) {
        lines.rows.push_back({Uuid::generateV7(), {{"quantity", Decimal(quantity)}}});
    }
    snapshot.tableParts.push_back(lines);
    return Record::fromSnapshot(makeTestSchema().get(Receipt::kRecordName), snapshot);
}

std::vector<Uuid> rowIds(const Record& receipt) {
    std::vector<Uuid> ids;
    for (const Row& row : receipt.tablePart(Receipt::kLines).rows()) {
        ids.push_back(row.id());
    }
    return ids;
}

} // namespace

TEST(ChangeSet, ContainsOnlyChanges) {
    {
        SCOPED_TRACE("поля");
        Record product = loadedProduct();
        product.set(Product::kTitle, "Гайка");
        ChangeSet changes = product.collectChanges();
        EXPECT_EQ(changes.record, "trade_product");
        EXPECT_EQ(changes.id, product.id());
        EXPECT_EQ(changes.baseVersion, 1);
        EXPECT_FALSE(changes.deleted.has_value());
        EXPECT_TRUE(changes.tableParts.empty());
        ASSERT_EQ(changes.fields.size(), 1U);
        EXPECT_EQ(changes.fields[0], (FieldValue{"title", std::string("Гайка")}));

        product.set(Product::kPrice, std::nullopt);
        changes = product.collectChanges();
        ASSERT_EQ(changes.fields.size(), 2U);
        EXPECT_EQ(changes.fields[1], (FieldValue{"price", Value{}}));
    }
    {
        SCOPED_TRACE("ничего не изменено");
        const ChangeSet changes = loadedReceipt().collectChanges();
        EXPECT_FALSE(changes.deleted.has_value());
        EXPECT_TRUE(changes.fields.empty());
        EXPECT_TRUE(changes.tableParts.empty());
    }
    {
        SCOPED_TRACE("пометка на удаление");
        Record product = loadedProduct();
        product.setDeleted(true);
        const ChangeSet deletion = product.collectChanges();
        EXPECT_EQ(deletion.deleted, std::optional<bool>(true));
        EXPECT_TRUE(deletion.fields.empty());

        product.acceptChanges(stamp(2));
        product.setDeleted(false);
        const ChangeSet restore = product.collectChanges();
        EXPECT_EQ(restore.deleted, std::optional<bool>(false));
        EXPECT_TRUE(restore.fields.empty());
    }
}

TEST(ChangeSet, ServerGetsSameStateAsClient) {
    {
        SCOPED_TRACE("изменения новой записи");
        Record receipt = Record::create(makeTestSchema().get(Receipt::kRecordName));
        receipt.set(Receipt::kDate, Date{});
        Row& row = receipt.tablePart("lines").addRow();
        row.set(Receipt::Line::kQuantity, Decimal(5));

        const ChangeSet changes = receipt.collectChanges();
        EXPECT_EQ(changes.baseVersion, 0);
        EXPECT_EQ(changes.fields, (std::vector<FieldValue>{{"date", Date{}}}));
        ASSERT_EQ(changes.tableParts.size(), 1U);
        ASSERT_EQ(changes.tableParts[0].rows.size(), 1U);
        const RowChange& added = changes.tableParts[0].rows[0];
        EXPECT_EQ(added.kind, RowChangeKind::Added);
        EXPECT_EQ(added.fields, (std::vector<FieldValue>{{"quantity", Decimal(5)}}));
        EXPECT_EQ(changes.tableParts[0].order, rowIds(receipt));
    }
    {
        SCOPED_TRACE("сервер создаёт запись");
        const auto descriptor = makeTestSchema().get(Receipt::kRecordName);
        Record client = Record::create(descriptor);
        client.set(Receipt::kDate, Date{});
        client.tablePart("lines").addRow().set(Receipt::Line::kQuantity, Decimal(1));
        client.tablePart("lines").addRow().set(Receipt::Line::kQuantity, Decimal(2));

        const ChangeSet changes = client.collectChanges();
        Record server = Record::create(descriptor, changes.id);
        server.applyChanges(changes);
        EXPECT_EQ(server.toSnapshot(), client.toSnapshot());
        EXPECT_EQ(server.collectChanges(), changes);
    }
    {
        SCOPED_TRACE("сервер изменяет запись");
        Record server = loadedReceipt();
        Record client = server;
        const std::vector<Uuid> ids = rowIds(client);
        client.setDeleted(true);
        client.set(Receipt::kDate, std::nullopt);
        TablePart& lines = client.tablePart("lines");
        lines.removeRow(ids[0]);
        lines.findRow(ids[1])->set(Receipt::Line::kQuantity, Decimal(20));
        lines.addRow().set(Receipt::Line::kQuantity, Decimal(4));
        lines.moveRow(ids[2], 0);

        const ChangeSet changes = client.collectChanges();
        server.applyChanges(changes);
        EXPECT_EQ(server.toSnapshot(), client.toSnapshot());
        EXPECT_EQ(server.collectChanges(), changes);
    }
    {
        SCOPED_TRACE("удалены все строки");
        Record server = loadedReceipt();
        Record client = server;
        for (const Uuid& id : rowIds(client)) {
            client.tablePart("lines").removeRow(id);
        }
        const ChangeSet changes = client.collectChanges();
        ASSERT_EQ(changes.tableParts.size(), 1U);
        EXPECT_EQ(changes.tableParts[0].order, std::vector<Uuid>{});
        server.applyChanges(changes);
        EXPECT_EQ(server.tablePart("lines").size(), 0U);
    }
}

TEST(ChangeSet, DescribesRowChanges) {
    {
        SCOPED_TRACE("строки и порядок");
        Record receipt = loadedReceipt();
        TablePart& lines = receipt.tablePart("lines");
        const std::vector<Uuid> ids = rowIds(receipt);
        lines.removeRow(ids[0]);
        lines.findRow(ids[1])->set(Receipt::Line::kQuantity, Decimal(20));
        lines.moveRow(ids[2], 0);
        const Uuid added = lines.addRow().id();

        const ChangeSet changes = receipt.collectChanges();
        ASSERT_EQ(changes.tableParts.size(), 1U);
        const TablePartChange& part = changes.tableParts[0];
        EXPECT_EQ(part.part, "lines");
        ASSERT_EQ(part.rows.size(), 3U);
        EXPECT_EQ(part.rows[0], (RowChange{RowChangeKind::Removed, ids[0]}));
        EXPECT_EQ(part.rows[1],
                  (RowChange{RowChangeKind::Modified, ids[1], {{"quantity", Decimal(20)}}}));
        EXPECT_EQ(part.rows[2], (RowChange{RowChangeKind::Added, added}));
        EXPECT_EQ(part.order, (std::vector<Uuid>{ids[2], ids[1], added}));
    }
    {
        SCOPED_TRACE("изменено поле строки");
        Record receipt = loadedReceipt();
        receipt.tablePart("lines").findRow(rowIds(receipt)[1])->set("quantity", Decimal(20));
        const ChangeSet changes = receipt.collectChanges();
        ASSERT_EQ(changes.tableParts.size(), 1U);
        EXPECT_EQ(changes.tableParts[0].rows.size(), 1U);
        EXPECT_FALSE(changes.tableParts[0].order.has_value());
    }
    {
        SCOPED_TRACE("строка переставлена");
        Record receipt = loadedReceipt();
        receipt.tablePart("lines").moveRow(rowIds(receipt)[0], 2);
        const ChangeSet changes = receipt.collectChanges();
        ASSERT_EQ(changes.tableParts.size(), 1U);
        EXPECT_TRUE(changes.tableParts[0].rows.empty());
        EXPECT_EQ(changes.tableParts[0].order, rowIds(receipt));
    }
}

TEST(ChangeSet, RejectsChangesForAnotherState) {
    {
        SCOPED_TRACE("версия уже другая");
        Record server = loadedProduct();
        Record first = server;
        Record second = server;
        first.set(Product::kTitle, "Гайка");
        second.set(Product::kPrice, Decimal(1));

        server.applyChanges(first.collectChanges());
        server.acceptChanges(stamp(2));
        const RecordSnapshot saved = server.toSnapshot();
        try {
            server.applyChanges(second.collectChanges());
            FAIL() << "нет конфликта версий";
        } catch (const VersionConflict& conflict) {
            EXPECT_EQ(conflict.expected(), 1);
            EXPECT_EQ(conflict.actual(), 2);
        }
        EXPECT_EQ(server.toSnapshot(), saved);
    }
    {
        SCOPED_TRACE("у записи свои изменения");
        Record server = loadedProduct();
        Record client = server;
        client.set(Product::kTitle, "Гайка");
        server.set(Product::kPrice, Decimal(1));
        const RecordSnapshot before = server.toSnapshot();
        EXPECT_THROW(server.applyChanges(client.collectChanges()), KernelError);
        EXPECT_EQ(server.toSnapshot(), before);
    }
}

TEST(ChangeSet, InvalidChangesLeaveRecordIntact) {
    Record server = loadedReceipt();
    const RecordSnapshot before = server.toSnapshot();
    const std::vector<Uuid> ids = rowIds(server);

    // Верные изменения: удалена первая строка, изменена вторая, добавлена новая.
    Record client = server;
    client.set(Receipt::kDate, std::nullopt);
    client.tablePart("lines").removeRow(ids[0]);
    client.tablePart("lines").findRow(ids[1])->set("quantity", Decimal(20));
    client.tablePart("lines").addRow();
    const ChangeSet valid = client.collectChanges();

    struct Case {
        const char* name;
        std::function<void(ChangeSet&)> spoil;
    };
    const std::vector<Case> cases = {
        {"другой Record", [](ChangeSet& c) { c.record = "trade_product"; }},
        {"другая запись", [](ChangeSet& c) { c.id = Uuid::generateV7(); }},
        {"другая версия", [](ChangeSet& c) { c.baseVersion = 0; }},
        {"неизвестное поле", [](ChangeSet& c) { c.fields[0].field = "weight"; }},
        {"повтор поля", [](ChangeSet& c) { c.fields.push_back(FieldValue(c.fields[0])); }},
        {"неверное значение", [](ChangeSet& c) { c.fields[0].value = true; }},
        {"неизвестная часть", [](ChangeSet& c) { c.tableParts[0].part = "services"; }},
        {"повтор части",
         [](ChangeSet& c) { c.tableParts.push_back(TablePartChange(c.tableParts[0])); }},
        {"неизвестное поле строки",
         [](ChangeSet& c) { c.tableParts[0].rows[1].fields[0].field = "weight"; }},
        {"неверное значение строки",
         [](ChangeSet& c) { c.tableParts[0].rows[1].fields[0].value = true; }},
        {"повтор строки",
         [](ChangeSet& c) { c.tableParts[0].rows.push_back(RowChange(c.tableParts[0].rows[1])); }},
        {"изменена несуществующая",
         [](ChangeSet& c) { c.tableParts[0].rows[1].rowId = Uuid::generateV7(); }},
        {"удалена несуществующая",
         [](ChangeSet& c) { c.tableParts[0].rows[0].rowId = Uuid::generateV7(); }},
        {"добавлена существующая",
         [&ids](ChangeSet& c) { c.tableParts[0].rows[2].rowId = ids[2]; }},
        {"добавлена с нулевым id", [](ChangeSet& c) { c.tableParts[0].rows[2].rowId = Uuid{}; }},
        {"поля у удалённой",
         [](ChangeSet& c) { c.tableParts[0].rows[0].fields = {{"quantity", Decimal(1)}}; }},
        {"нет порядка", [](ChangeSet& c) { c.tableParts[0].order.reset(); }},
        {"в порядке не все строки", [](ChangeSet& c) { c.tableParts[0].order->pop_back(); }},
        {"в порядке лишняя строка",
         [](ChangeSet& c) { c.tableParts[0].order->push_back(Uuid::generateV7()); }},
        {"в порядке повтор",
         [](ChangeSet& c) { c.tableParts[0].order->back() = c.tableParts[0].order->front(); }},
    };
    for (const Case& item : cases) {
        ChangeSet changes = valid;
        item.spoil(changes);
        EXPECT_THROW(server.applyChanges(changes), KernelError) << item.name;
        EXPECT_EQ(server.toSnapshot(), before) << item.name;
        EXPECT_FALSE(server.isModified()) << item.name;
    }

    EXPECT_NO_THROW(server.applyChanges(valid));
    EXPECT_EQ(server.toSnapshot(), client.toSnapshot());
}

TEST(ChangeSet, AcceptMakesCurrentStateOriginal) {
    Record receipt = loadedReceipt();
    receipt.set(Receipt::kDate, std::nullopt);
    receipt.tablePart("lines").removeRow(rowIds(receipt)[0]);
    receipt.tablePart("lines").addRow();

    EXPECT_THROW(receipt.acceptChanges(stamp(0)), KernelError);
    EXPECT_THROW(receipt.acceptChanges(stamp(1)), KernelError);
    EXPECT_TRUE(receipt.isModified());

    receipt.acceptChanges(stamp(2));
    EXPECT_EQ(receipt.version(), 2);
    EXPECT_FALSE(receipt.isModified());
    EXPECT_TRUE(receipt.collectChanges().tableParts.empty());

    Record created = Record::create(makeTestSchema().get(Product::kRecordName));
    created.acceptChanges(stamp(1));
    EXPECT_FALSE(created.isNew());
    EXPECT_FALSE(created.isModified());
}
