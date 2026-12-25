#include "TestSchema.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/Record.hpp>

#include <gtest/gtest.h>

#include <cstdint>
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

template <typename T>
concept ValidKeyType = requires { typename FieldKey<T>; };

static_assert(ValidKeyType<std::int64_t>);
static_assert(!ValidKeyType<int>);
static_assert(!ValidKeyType<double>);

RecordSnapshot productSnapshot() {
    RecordSnapshot snapshot;
    snapshot.record = Product::kRecordName;
    snapshot.id = Uuid::generateV7();
    snapshot.version = 3;
    snapshot.audit = testAudit();
    snapshot.fields = {{"title", std::string("Болт")}, {"price", Decimal(1050, 2)}};
    return snapshot;
}

RecordSnapshot receiptSnapshot() {
    RecordSnapshot snapshot;
    snapshot.record = Receipt::kRecordName;
    snapshot.id = Uuid::generateV7();
    snapshot.version = 1;
    snapshot.audit = testAudit();
    snapshot.deleted = true;
    snapshot.fields = {{"date", Date{}}};
    snapshot.tableParts = {{"lines",
                            {{Uuid::generateV7(), {{"quantity", Decimal(5)}}},
                             {Uuid::generateV7(), {{"quantity", Decimal(7)}}}}}};
    return snapshot;
}

Record loadedProduct() {
    return Record::fromSnapshot(makeTestSchema().get(Product::kRecordName), productSnapshot());
}

} // namespace

TEST(Record, NewRecordIsEmptyUntilFilled) {
    {
        SCOPED_TRACE("свойства и поля");
        const Record product = Record::create(makeTestSchema().get(Product::kRecordName));
        EXPECT_FALSE(product.id().isNil());
        EXPECT_EQ(product.version(), 0);
        EXPECT_TRUE(product.isNew());
        EXPECT_TRUE(product.isModified());
        EXPECT_FALSE(product.isDeleted());
        EXPECT_EQ(product.descriptor().name, "trade_product");
        for (const auto& field : product.descriptor().fields.all()) {
            EXPECT_TRUE(isNull(product.get(field.name))) << field.name;
        }
    }
    {
        SCOPED_TRACE("заданный id");
        const auto descriptor = makeTestSchema().get(Product::kRecordName);
        const Uuid id = Uuid::generateV7();
        EXPECT_EQ(Record::create(descriptor, id).id(), id);
        EXPECT_THROW(Record::create(descriptor, Uuid{}), KernelError);
        EXPECT_THROW(Record::create(nullptr), KernelError);
    }
    {
        SCOPED_TRACE("снимок");
        const Record receipt = Record::create(makeTestSchema().get(Receipt::kRecordName));
        const RecordSnapshot snapshot = receipt.toSnapshot();
        EXPECT_EQ(snapshot.version, 0);
        EXPECT_TRUE(snapshot.fields.empty());
        EXPECT_TRUE(snapshot.tableParts.empty());
    }
    {
        SCOPED_TRACE("поля по имени и по ключу");
        Record product = Record::create(makeTestSchema().get(Product::kRecordName));
        EXPECT_EQ(product.get(Product::kTitle), std::nullopt);

        product.set(Product::kTitle, "Болт");
        product.set("price", Decimal(1050, 2));
        product.set(Product::kAcmeDiscount, Decimal(5));
        EXPECT_EQ(product.get("title"), Value(std::string("Болт")));
        EXPECT_EQ(product.get(Product::kPrice), Decimal(1050, 2));
        EXPECT_EQ(product.get("acme_discount"), Value(Decimal(5)));

        product.set(Product::kPrice, std::nullopt);
        EXPECT_TRUE(isNull(product.get("price")));
    }
}

TEST(Record, RejectedValueChangesNothing) {
    Record product = loadedProduct();
    const RecordSnapshot before = product.toSnapshot();
    constexpr FieldKey<Uuid> kWrongTitle{"title"};
    constexpr FieldKey<std::string> kUnknown{"weight"};

    EXPECT_THROW(product.set("weight", Decimal(1)), KernelError);
    EXPECT_THROW(product.set(kUnknown, "1"), KernelError);
    EXPECT_THROW(product.get("weight"), KernelError);
    EXPECT_THROW(product.get(kUnknown), KernelError);
    EXPECT_THROW(product.set("title", true), KernelError);
    EXPECT_THROW(product.set(Product::kTitle, std::string(101, 'a')), KernelError);
    EXPECT_THROW(product.set(Product::kPrice, Decimal(1, 3)), KernelError);
    EXPECT_THROW(product.set(kWrongTitle, Uuid::generateV7()), KernelError);
    // Даже очистить поле ключом не того типа нельзя.
    EXPECT_THROW(product.set(kWrongTitle, std::nullopt), KernelError);
    EXPECT_THROW(product.get(kWrongTitle), KernelError);

    EXPECT_EQ(product.toSnapshot(), before);
    EXPECT_FALSE(product.isModified());
}

TEST(Record, KnowsWhatIsModified) {
    {
        SCOPED_TRACE("поля");
        Record product = loadedProduct();
        EXPECT_FALSE(product.isModified());

        product.set(Product::kTitle, "Гайка");
        EXPECT_TRUE(product.isModified());
        product.set(Product::kTitle, "Болт");
        EXPECT_FALSE(product.isModified());

        product.set(Product::kPrice, std::nullopt);
        EXPECT_TRUE(product.isModified());
        product.set(Product::kPrice, Decimal(105, 1));
        EXPECT_FALSE(product.isModified());
    }
    {
        SCOPED_TRACE("пометка на удаление");
        Record product = loadedProduct();
        product.setDeleted(true);
        EXPECT_TRUE(product.isDeleted());
        EXPECT_TRUE(product.isModified());
        product.setDeleted(false);
        EXPECT_FALSE(product.isModified());
    }
    {
        SCOPED_TRACE("изменена только пометка");
        const Schema schema = makeTestSchema();
        Record created = Record::create(schema.get(Product::kRecordName));
        created.setDeleted(true);
        EXPECT_FALSE(created.changesOnlyDeletionMark());

        Record product = loadedProduct();
        EXPECT_FALSE(product.changesOnlyDeletionMark());
        product.setDeleted(true);
        EXPECT_TRUE(product.changesOnlyDeletionMark());
        product.set(Product::kPrice, std::nullopt);
        EXPECT_FALSE(product.changesOnlyDeletionMark());

        // В снимке поступление уже помечено: снять пометку - тоже изменение только пометки.
        Record receipt = Record::fromSnapshot(schema.get(Receipt::kRecordName), receiptSnapshot());
        receipt.setDeleted(false);
        EXPECT_TRUE(receipt.changesOnlyDeletionMark());
        receipt.tablePart(Receipt::kLines).addRow();
        EXPECT_FALSE(receipt.changesOnlyDeletionMark());
    }
}

TEST(Record, ValidateFindsEmptyRequiredFields) {
    Record receipt = Record::create(makeTestSchema().get(Receipt::kRecordName));
    TablePart& lines = receipt.tablePart(Receipt::kLines);
    Row& first = lines.addRow();
    first.set(Receipt::Line::kProduct, Uuid::generateV7());
    first.set(Receipt::Line::kQuantity, Decimal(1));
    lines.addRow().set(Receipt::Line::kProduct, Uuid::generateV7());

    const auto errors = receipt.validate();
    ASSERT_EQ(errors.size(), 2U);
    EXPECT_EQ(errors[0].path, "date");
    EXPECT_FALSE(errors[0].message.empty());
    EXPECT_EQ(errors[1].path, "lines[2].quantity");

    receipt.set(Receipt::kDate, Date{});
    lines.removeRow(lines.rows()[1].id());
    EXPECT_TRUE(receipt.validate().empty());
}

TEST(Record, SnapshotRestoresRecord) {
    {
        SCOPED_TRACE("запись из снимка");
        const Schema schema = makeTestSchema();
        for (const RecordSnapshot& snapshot : {productSnapshot(), receiptSnapshot()}) {
            const Record record = Record::fromSnapshot(schema.get(snapshot.record), snapshot);
            EXPECT_EQ(record.toSnapshot(), snapshot);
            EXPECT_EQ(record.version(), snapshot.version);
            EXPECT_EQ(record.isDeleted(), snapshot.deleted);
            EXPECT_FALSE(record.isNew());
            EXPECT_FALSE(record.isModified());
        }
    }
    {
        SCOPED_TRACE("возврат к снимку");
        const RecordSnapshot original = receiptSnapshot();
        Record receipt = Record::fromSnapshot(makeTestSchema().get(Receipt::kRecordName), original);
        receipt.set(Receipt::kDate, std::nullopt);
        receipt.setDeleted(false);
        TablePart& lines = receipt.tablePart(Receipt::kLines);
        const Uuid first = lines.rows()[0].id();
        const Uuid second = lines.rows()[1].id();
        lines.findRow(second)->set(Receipt::Line::kQuantity, Decimal(8));
        lines.removeRow(first);
        lines.addRow().set(Receipt::Line::kQuantity, Decimal(1));

        receipt.revertTo(original);
        EXPECT_FALSE(receipt.isModified());
        EXPECT_EQ(receipt.toSnapshot(), original);
    }
}

TEST(Record, FromSnapshotRejectsMismatch) {
    const auto descriptor = makeTestSchema().get(Receipt::kRecordName);
    struct Case {
        const char* name;
        std::function<void(RecordSnapshot&)> spoil;
    };
    const std::vector<Case> cases = {
        {"другой Record", [](RecordSnapshot& s) { s.record = "trade_product"; }},
        {"нулевой id", [](RecordSnapshot& s) { s.id = Uuid{}; }},
        {"версия 0", [](RecordSnapshot& s) { s.version = 0; }},
        {"нет автора", [](RecordSnapshot& s) { s.audit.reset(); }},
        {"нулевой создатель", [](RecordSnapshot& s) { s.audit->createdBy = Uuid{}; }},
        {"нулевой изменивший", [](RecordSnapshot& s) { s.audit->updatedBy = Uuid{}; }},
        {"неизвестное поле", [](RecordSnapshot& s) { s.fields[0].field = "weight"; }},
        {"неверное значение", [](RecordSnapshot& s) { s.fields[0].value = true; }},
        {"повтор поля", [](RecordSnapshot& s) { s.fields.push_back(FieldValue(s.fields[0])); }},
        {"неизвестная часть", [](RecordSnapshot& s) { s.tableParts[0].part = "services"; }},
        {"повтор части",
         [](RecordSnapshot& s) { s.tableParts.push_back(TablePartSnapshot(s.tableParts[0])); }},
        {"нулевой id строки", [](RecordSnapshot& s) { s.tableParts[0].rows[0].id = Uuid{}; }},
        {"повтор id строки",
         [](RecordSnapshot& s) { s.tableParts[0].rows[1].id = s.tableParts[0].rows[0].id; }},
        {"неизвестное поле строки",
         [](RecordSnapshot& s) { s.tableParts[0].rows[0].fields[0].field = "weight"; }},
        {"неверное значение строки",
         [](RecordSnapshot& s) { s.tableParts[0].rows[0].fields[0].value = true; }},
    };
    for (const Case& item : cases) {
        RecordSnapshot snapshot = receiptSnapshot();
        item.spoil(snapshot);
        EXPECT_THROW(Record::fromSnapshot(descriptor, snapshot), KernelError) << item.name;
    }
}

TEST(Record, AcceptedChangesAreSaved) {
    {
        SCOPED_TRACE("автор и время");
        const DateTime created = DateTime::parse("2026-12-16T10:00:00Z").value();
        const DateTime updated = DateTime::parse("2026-12-17T11:30:00Z").value();
        Record product = Record::create(makeTestSchema().get(Product::kRecordName));
        EXPECT_FALSE(product.audit().has_value());
        EXPECT_FALSE(product.toSnapshot().audit.has_value());

        product.acceptChanges({1, kAdministratorUserId, created});
        EXPECT_FALSE(product.isNew());
        EXPECT_FALSE(product.isModified());
        EXPECT_EQ(product.audit(),
                  (AuditInfo{kAdministratorUserId, created, kAdministratorUserId, created}));

        product.acceptChanges({2, kRegularUserId, updated});
        EXPECT_EQ(product.audit(),
                  (AuditInfo{kAdministratorUserId, created, kRegularUserId, updated}));
        EXPECT_EQ(product.toSnapshot().audit, product.audit());
    }
    {
        SCOPED_TRACE("без автора");
        Record product = loadedProduct();
        product.set(Product::kTitle, "Гайка");
        const RecordSnapshot before = product.toSnapshot();
        EXPECT_THROW(product.acceptChanges({4, Uuid{}, DateTime{}}), KernelError);
        EXPECT_EQ(product.toSnapshot(), before);
        EXPECT_TRUE(product.isModified());
    }
    {
        SCOPED_TRACE("изменения приняты");
        Record receipt =
            Record::fromSnapshot(makeTestSchema().get(Receipt::kRecordName), receiptSnapshot());
        TablePart& lines = receipt.tablePart(Receipt::kLines);
        receipt.set(Receipt::kDate, std::nullopt);
        lines.removeRow(lines.rows()[0].id());
        lines.addRow();
        // Версия только растёт.
        EXPECT_THROW(receipt.acceptChanges(stamp(0)), KernelError);
        EXPECT_THROW(receipt.acceptChanges(stamp(1)), KernelError);
        EXPECT_TRUE(receipt.isModified());

        receipt.acceptChanges(stamp(2));
        EXPECT_EQ(receipt.version(), 2);
        EXPECT_FALSE(receipt.isModified());
        EXPECT_TRUE(receipt.collectChanges().tableParts.empty());
    }
}
