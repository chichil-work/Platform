#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/protocol/RecordMessages.hpp>
#include <platform/protocol/UuidBytes.hpp>
#include <platform/protocol/envelope.pb.h>
#include <platform/protocol/records.pb.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace platform::kernel;
using platform::protocol::fromMessage;
using platform::protocol::ProtocolError;
using platform::protocol::toMessage;

namespace proto = platform::protocol::v1;

namespace {

AuditInfo testAudit() {
    return {kAdministratorUserId, DateTime::parse("2026-12-16T10:00:00Z").value(), kRegularUserId,
            DateTime::parse("2026-12-17T11:30:00.000001Z").value()};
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

proto::RecordSnapshot messageOf(const RecordSnapshot& snapshot) {
    proto::RecordSnapshot message;
    toMessage(snapshot, message);
    return message;
}

proto::ChangeSet messageOf(const ChangeSet& changes) {
    proto::ChangeSet message;
    toMessage(changes, message);
    return message;
}

} // namespace

TEST(RecordMessages, RoundTrip) {
    {
        SCOPED_TRACE("снимок");
        const RecordSnapshot snapshot = fullSnapshot();
        EXPECT_EQ(fromMessage(messageOf(snapshot)), snapshot);
    }
    {
        SCOPED_TRACE("изменения");
        const ChangeSet changes = fullChangeSet();
        EXPECT_EQ(fromMessage(messageOf(changes)), changes);
    }
    {
        SCOPED_TRACE("нет значения и пустое - разное");
        ChangeSet changes = fullChangeSet();
        changes.deleted = std::nullopt;
        changes.tableParts[0].order = std::nullopt;
        ChangeSet decoded = fromMessage(messageOf(changes));
        EXPECT_FALSE(decoded.deleted.has_value());
        EXPECT_FALSE(decoded.tableParts[0].order.has_value());

        changes.deleted = false;
        changes.tableParts[0].order = std::vector<Uuid>{};
        decoded = fromMessage(messageOf(changes));
        EXPECT_EQ(decoded.deleted, std::optional<bool>(false));
        ASSERT_TRUE(decoded.tableParts[0].order.has_value());
        EXPECT_TRUE(decoded.tableParts[0].order->empty());
    }
    {
        SCOPED_TRACE("снимок без автора");
        RecordSnapshot snapshot = fullSnapshot();
        snapshot.audit.reset();
        EXPECT_FALSE(fromMessage(messageOf(snapshot)).audit.has_value());
    }
    {
        SCOPED_TRACE("запрос списка");
        ListQuery query;
        query.record = "trade_product";
        query.fields = {"title", "unit"};
        query.conditions = {{"price", Comparison::Greater, Decimal(100, 2)},
                            {"unit", Comparison::NotEmpty},
                            {"title", Comparison::Contains, std::string("болт")}};
        query.sort = {"price", false};
        query.after = ListPosition{Value{}, Uuid::generateV7()};
        query.limit = 7;
        query.withDeleted = true;
        proto::List message;
        toMessage(query, message);
        const ListQuery decoded = fromMessage(message);
        EXPECT_EQ(decoded.record, query.record);
        EXPECT_EQ(decoded.fields, query.fields);
        ASSERT_EQ(decoded.conditions.size(), 3U);
        for (std::size_t i = 0; i < 3; ++i) {
            EXPECT_EQ(decoded.conditions[i].field, query.conditions[i].field);
            EXPECT_EQ(decoded.conditions[i].comparison, query.conditions[i].comparison);
            EXPECT_EQ(decoded.conditions[i].value, query.conditions[i].value);
        }
        EXPECT_EQ(decoded.sort.field, "price");
        EXPECT_FALSE(decoded.sort.descending);
        EXPECT_EQ(decoded.after, query.after);
        EXPECT_EQ(decoded.limit, 7U);
        EXPECT_TRUE(decoded.withDeleted);
    }
    {
        SCOPED_TRACE("часть списка");
        ListPage page;
        page.rows = {{Uuid::generateV7(),
                      4,
                      true,
                      DateTime::parse("2026-12-16T10:00:00.5Z").value(),
                      {{std::string("Болт")}, {Uuid::generateV7(), std::string("шт")}, {}}}};
        page.next = ListPosition{Decimal(1250, 2), page.rows.front().id};
        proto::Listed message;
        toMessage(page, message);
        const ListPage decoded = fromMessage(message);
        EXPECT_EQ(decoded.rows, page.rows);
        EXPECT_EQ(decoded.next, page.next);
    }
}

TEST(RecordMessages, RejectsInvalidMessages) {
    {
        SCOPED_TRACE("изменения");
        const proto::ChangeSet valid = messageOf(fullChangeSet());
        ASSERT_NO_THROW(fromMessage(valid));

        const std::string shortId(15, 'a');
        const auto setValue = [](const std::function<void(proto::Value&)>& set) {
            return [set](proto::ChangeSet& c) { set(*c.mutable_fields(0)->mutable_value()); };
        };
        const auto setDate = [&setValue](std::int32_t days) {
            return setValue([days](proto::Value& v) { v.set_date_value(days); });
        };
        const auto setDateTime = [&setValue](std::int64_t microseconds) {
            return setValue(
                [microseconds](proto::Value& v) { v.set_date_time_value(microseconds); });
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
            {"масштаб больше int", setValue([](proto::Value& v) {
                 v.mutable_decimal_value()->set_scale(4'000'000'000U);
             })},
            {"слишком много цифр", setValue([](proto::Value& v) {
                 v.mutable_decimal_value()->set_coefficient(
                     std::numeric_limits<std::int64_t>::min());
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
            proto::ChangeSet message = valid;
            item.spoil(message);
            EXPECT_THROW(fromMessage(message), ProtocolError) << item.name;
        }
    }
    {
        SCOPED_TRACE("автор в снимке");
        const proto::RecordSnapshot valid = messageOf(fullSnapshot());
        proto::RecordSnapshot message = valid;
        message.mutable_audit()->set_created_by("abc");
        EXPECT_THROW(fromMessage(message), ProtocolError);
        message = valid;
        message.mutable_audit()->clear_updated_by();
        EXPECT_THROW(fromMessage(message), ProtocolError);
        message = valid;
        message.mutable_audit()->set_updated_at(std::numeric_limits<std::int64_t>::max());
        EXPECT_THROW(fromMessage(message), ProtocolError);
    }
    {
        SCOPED_TRACE("список");
        proto::List query;
        query.add_conditions()->set_field("price");
        EXPECT_THROW(fromMessage(query), ProtocolError);
        query.clear_conditions();
        EXPECT_NO_THROW(fromMessage(query));
        query.mutable_after()->mutable_value()->mutable_null_value();
        EXPECT_THROW(fromMessage(query), ProtocolError);
        proto::Listed page;
        page.add_rows()->set_id(platform::protocol::uuidToBytes(Uuid::generateV7()));
        EXPECT_NO_THROW(fromMessage(page));
        page.mutable_rows(0)->add_cells();
        EXPECT_THROW(fromMessage(page), ProtocolError);
    }
}
