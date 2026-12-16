#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/protocol/RecordCodec.hpp>
#include <platform/protocol/records.pb.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace platform::kernel;
using platform::protocol::decodeChangeSet;
using platform::protocol::decodeRecordSnapshot;
using platform::protocol::encode;
using platform::protocol::kMaxMessageBytes;
using platform::protocol::ProtocolError;

namespace proto = platform::protocol::v1;

namespace {

AuditInfo testAudit() {
    return {kAdministratorUserId, DateTime::parse("2026-12-16T10:00:00Z").value(), kRegularUserId,
            DateTime::parse("2026-12-17T11:30:00.000001Z").value()};
}

SaveStamp stamp(std::int64_t version) {
    return {version, kAdministratorUserId, DateTime::now()};
}

RecordSnapshot fullSnapshot() {
    RecordSnapshot snapshot;
    snapshot.record = "trade_product";
    snapshot.id = Uuid::generateV7();
    snapshot.version = 7;
    snapshot.audit = testAudit();
    snapshot.deleted = true;
    snapshot.fields = {
        {"empty", Value{}},
        {"active", true},
        {"count", std::int64_t{-42}},
        {"smallest", std::numeric_limits<std::int64_t>::min()},
        {"price", Decimal(-1050, 2)},
        {"title", std::string("Болт М8 \"оцинкованный\"")},
        {"blank", std::string()},
        {"old_date", Date::parse("1812-09-07").value()},
        {"first_date", Date::parse("0001-01-01").value()},
        {"last_date", Date::parse("9999-12-31").value()},
        {"old_time", DateTime::parse("1969-12-31T23:59:59.5Z").value()},
        {"last_time", DateTime::parse("9999-12-31T23:59:59.999999Z").value()},
        {"unit", Uuid::generateV7()},
    };
    snapshot.tableParts = {{"lines",
                            {{Uuid::generateV7(), {{"quantity", Decimal(5)}}},
                             {Uuid::generateV7(), {{"quantity", Decimal(-7, 3)}}}}}};
    return snapshot;
}

ChangeSet fullChangeSet() {
    const Uuid modified = Uuid::generateV7();
    const Uuid added = Uuid::generateV7();
    ChangeSet changes;
    changes.record = "trade_receipt";
    changes.id = Uuid::generateV7();
    changes.baseVersion = 3;
    changes.deleted = false;
    changes.fields = {{"title", std::string("Гайка")}, {"price", Value{}}};

    TablePartChange lines{"lines"};
    lines.rows.push_back({RowChangeKind::Removed, Uuid::generateV7()});
    lines.rows.push_back({RowChangeKind::Modified, modified, {{"quantity", Decimal(20)}}});
    lines.rows.push_back({RowChangeKind::Added, added, {{"quantity", Decimal(1, 1)}}});
    lines.order = std::vector<Uuid>{added, modified};
    changes.tableParts.push_back(lines);
    return changes;
}

// Верный ChangeSet, испорченный на уровне сообщения Protobuf.
std::string spoiledChangeSet(const std::function<void(proto::ChangeSet&)>& spoil) {
    proto::ChangeSet message;
    if (!message.ParseFromString(encode(fullChangeSet()))) {
        throw std::logic_error("неверная заготовка");
    }
    spoil(message);
    return message.SerializeAsString();
}

} // namespace

TEST(RecordCodec, SnapshotRoundTrip) {
    const RecordSnapshot snapshot = fullSnapshot();
    EXPECT_EQ(decodeRecordSnapshot(encode(snapshot)), snapshot);
}

TEST(RecordCodec, ChangeSetRoundTrip) {
    const ChangeSet changes = fullChangeSet();
    EXPECT_EQ(decodeChangeSet(encode(changes)), changes);
}

TEST(RecordCodec, KeepsDifferenceBetweenMissingAndEmpty) {
    ChangeSet changes = fullChangeSet();
    changes.deleted = std::nullopt;
    changes.tableParts[0].order = std::nullopt;
    ChangeSet decoded = decodeChangeSet(encode(changes));
    EXPECT_FALSE(decoded.deleted.has_value());
    EXPECT_FALSE(decoded.tableParts[0].order.has_value());

    changes.deleted = false;
    changes.tableParts[0].order = std::vector<Uuid>{};
    decoded = decodeChangeSet(encode(changes));
    EXPECT_EQ(decoded.deleted, std::optional<bool>(false));
    ASSERT_TRUE(decoded.tableParts[0].order.has_value());
    EXPECT_TRUE(decoded.tableParts[0].order->empty());
}

TEST(RecordCodec, ClientChangesReachServer) {
    SchemaBuilder builder;
    builder.addModule({"trade", {}});
    builder.addRecord("trade",
                      {"trade_receipt",
                       FieldSet({{"date", FieldType::date(), true}, {"note", FieldType::text()}}),
                       {{"lines", FieldSet({{"quantity", FieldType::decimal(15, 3), true}})}}});
    const Schema schema = std::move(builder).build();
    const auto descriptor = schema.get("trade_receipt");

    // Создание.
    Record client = Record::create(descriptor);
    client.set("date", Date::parse("2026-12-16").value());
    client.tablePart("lines").addRow().set("quantity", Decimal(5));
    client.tablePart("lines").addRow().set("quantity", Decimal(6));
    const ChangeSet creation = decodeChangeSet(encode(client.collectChanges()));
    Record server = Record::create(descriptor, creation.id);
    server.applyChanges(creation);
    const SaveStamp saved1 = stamp(1);
    server.acceptChanges(saved1);
    client.acceptChanges(saved1);

    // Изменение.
    client.set("note", std::string("Срочно"));
    client.tablePart("lines").removeRow(client.tablePart("lines").rows()[0].id());
    client.tablePart("lines").addRow().set("quantity", Decimal(7));
    server.applyChanges(decodeChangeSet(encode(client.collectChanges())));
    const SaveStamp saved2 = stamp(2);
    server.acceptChanges(saved2);
    client.acceptChanges(saved2);
    EXPECT_EQ(server.toSnapshot(), client.toSnapshot());

    // Другой клиент загружает запись.
    const Record loaded =
        Record::fromSnapshot(descriptor, decodeRecordSnapshot(encode(server.toSnapshot())));
    EXPECT_EQ(loaded.toSnapshot(), client.toSnapshot());
}

TEST(RecordCodec, RejectsDamagedBytes) {
    const std::string garbage = "\xFF\xFF\xFF\xFF";
    EXPECT_THROW(decodeChangeSet(garbage), ProtocolError);
    EXPECT_THROW(decodeRecordSnapshot(garbage), ProtocolError);
    EXPECT_THROW(decodeChangeSet(""), ProtocolError);
    EXPECT_THROW(decodeRecordSnapshot(""), ProtocolError);

    std::string changes = encode(fullChangeSet());
    changes.pop_back();
    EXPECT_THROW(decodeChangeSet(changes), ProtocolError);
    std::string snapshot = encode(fullSnapshot());
    snapshot.pop_back();
    EXPECT_THROW(decodeRecordSnapshot(snapshot), ProtocolError);
}

TEST(RecordCodec, RejectsTooLargeMessages) {
    const std::string large(kMaxMessageBytes + 1, 'a');
    EXPECT_THROW(decodeChangeSet(large), ProtocolError);
    EXPECT_THROW(decodeRecordSnapshot(large), ProtocolError);

    RecordSnapshot snapshot = fullSnapshot();
    snapshot.fields.push_back({"text", large});
    EXPECT_THROW(encode(snapshot), ProtocolError);
    ChangeSet changes = fullChangeSet();
    changes.fields.push_back({"text", large});
    EXPECT_THROW(encode(changes), ProtocolError);
}

TEST(RecordCodec, RejectsInvalidMessages) {
    ASSERT_NO_THROW(decodeChangeSet(spoiledChangeSet([](proto::ChangeSet&) {})));

    const std::string shortId(15, 'a');
    const auto setValue = [](const std::function<void(proto::Value&)>& set) {
        return [set](proto::ChangeSet& c) { set(*c.mutable_fields(0)->mutable_value()); };
    };
    const auto setDate = [&setValue](std::int32_t days) {
        return setValue([days](proto::Value& v) { v.set_date_value(days); });
    };
    const auto setDateTime = [&setValue](std::int64_t microseconds) {
        return setValue([microseconds](proto::Value& v) { v.set_date_time_value(microseconds); });
    };
    const auto setKind = [](int kind) {
        return [kind](proto::ChangeSet& c) {
            c.mutable_table_parts(0)->mutable_rows(0)->set_kind(
                static_cast<proto::RowChangeKind>(kind));
        };
    };

    struct Case {
        const char* name;
        std::function<void(proto::ChangeSet&)> spoil;
    };
    const std::vector<Case> cases = {
        {"короткий id", [&](proto::ChangeSet& c) { c.set_id(shortId); }},
        {"нет id", [](proto::ChangeSet& c) { c.clear_id(); }},
        {"короткий id строки",
         [&](proto::ChangeSet& c) {
             c.mutable_table_parts(0)->mutable_rows(0)->set_row_id(shortId);
         }},
        {"короткий id в порядке",
         [&](proto::ChangeSet& c) {
             c.mutable_table_parts(0)->mutable_order()->add_row_ids(shortId);
         }},
        {"короткая ссылка", setValue([&](proto::Value& v) { v.set_uuid_value(shortId); })},
        {"нет значения", [](proto::ChangeSet& c) { c.mutable_fields(0)->clear_value(); }},
        {"пустое сообщение значения", setValue([](proto::Value& v) { v.Clear(); })},
        {"масштаб числа",
         setValue([](proto::Value& v) { v.mutable_decimal_value()->set_scale(19); })},
        {"масштаб больше int",
         setValue([](proto::Value& v) { v.mutable_decimal_value()->set_scale(4'000'000'000U); })},
        {"слишком много цифр", setValue([](proto::Value& v) {
             v.mutable_decimal_value()->set_coefficient(std::numeric_limits<std::int64_t>::min());
         })},
        {"дата после 9999 года", setDate(2'932'897)},
        {"дата до 0001 года", setDate(-719'163)},
        // Год 67562: в 16 битах он превратился бы в 2026.
        {"дата с переполнением года", setDate(23'957'000)},
        {"наибольшая дата", setDate(std::numeric_limits<std::int32_t>::max())},
        {"наименьшая дата", setDate(std::numeric_limits<std::int32_t>::min())},
        {"наибольшее время", setDateTime(std::numeric_limits<std::int64_t>::max())},
        {"наименьшее время", setDateTime(std::numeric_limits<std::int64_t>::min())},
        {"вид изменения не задан", setKind(0)},
        {"неизвестный вид изменения", setKind(99)},
    };
    for (const Case& item : cases) {
        const std::string bytes = spoiledChangeSet(item.spoil);
        EXPECT_THROW(decodeChangeSet(bytes), ProtocolError) << item.name;
    }
}

TEST(RecordCodec, HandlesAudit) {
    RecordSnapshot snapshot = fullSnapshot();
    snapshot.audit.reset();
    EXPECT_FALSE(decodeRecordSnapshot(encode(snapshot)).audit.has_value());

    proto::RecordSnapshot valid;
    ASSERT_TRUE(valid.ParseFromString(encode(fullSnapshot())));
    proto::RecordSnapshot message = valid;
    message.mutable_audit()->set_created_by("abc");
    EXPECT_THROW(decodeRecordSnapshot(message.SerializeAsString()), ProtocolError);
    message = valid;
    message.mutable_audit()->clear_updated_by();
    EXPECT_THROW(decodeRecordSnapshot(message.SerializeAsString()), ProtocolError);
    message = valid;
    message.mutable_audit()->set_updated_at(std::numeric_limits<std::int64_t>::max());
    EXPECT_THROW(decodeRecordSnapshot(message.SerializeAsString()), ProtocolError);
}

TEST(RecordCodec, OneChangedFieldIsSmallerThanSnapshot) {
    std::vector<FieldDescriptor> fields;
    for (int i = 0; i < 20; ++i) {
        fields.push_back({"field_" + std::to_string(i), FieldType::string(50)});
    }
    SchemaBuilder builder;
    builder.addModule({"trade", {}});
    builder.addRecord("trade", {"trade_product", FieldSet(fields)});
    const Schema schema = std::move(builder).build();

    Record record = Record::create(schema.get("trade_product"));
    for (const FieldDescriptor& field : fields) {
        record.set(field.name, std::string("Значение поля"));
    }
    record.acceptChanges(stamp(1));
    record.set("field_5", std::string("Новое значение"));

    const std::size_t changesSize = encode(record.collectChanges()).size();
    const std::size_t snapshotSize = encode(record.toSnapshot()).size();
    EXPECT_LT(changesSize * 5, snapshotSize);
}
