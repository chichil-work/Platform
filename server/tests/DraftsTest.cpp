#include "Drafts.hpp"

#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/Error.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/Value.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using platform::client::Draft;
using platform::client::RestoredDraft;
using platform::client::restoreDraft;
using platform::kernel::DateTime;
using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::kernel::FieldValue;
using platform::kernel::KernelError;
using platform::kernel::Record;
using platform::kernel::RecordDescriptor;
using platform::kernel::SaveStamp;
using platform::kernel::Schema;
using platform::kernel::SchemaBuilder;
using platform::kernel::Uuid;
using platform::kernel::Value;

namespace {

Schema schemaOf(RecordDescriptor record) {
    SchemaBuilder builder;
    builder.addModule({"trade", {}});
    builder.addRecord("trade", std::move(record));
    return std::move(builder).build();
}

Value text(const std::string& value) {
    return Value(value);
}

Value integer(std::int64_t value) {
    return Value(value);
}

} // namespace

// Черновик записан до обновления: прежние имена заменяются нынешними, о том, что применить нельзя,
// сообщается (D-092).
TEST(Drafts, FollowSchemaChanges) {
    const Schema old = schemaOf(
        {"trade_item",
         FieldSet({{"title", FieldType::text()},
                   {"code", FieldType::text()},
                   {"size", FieldType::text()},
                   {"weight", FieldType::integer()}}),
         {{"lines", FieldSet({{"count", FieldType::integer()}, {"note", FieldType::text()}})}}});
    RecordDescriptor renamed{"trade_product", FieldSet()};
    renamed.previousNames = {"trade_item"};
    // Порядок полей другой, size теперь число, weight больше нет.
    renamed.fields = FieldSet({{"size", FieldType::integer()},
                               {"code", FieldType::text()},
                               {"name", FieldType::text(), false, {}, {"title"}}});
    renamed.tableParts = {{"rows",
                           FieldSet({{"quantity", FieldType::integer(), false, {}, {"count"}},
                                     {"note", FieldType::text()}}),
                           {},
                           {"lines"}}};
    const Schema current = schemaOf(std::move(renamed));

    Record record = Record::create(old.get("trade_item"));
    record.set("title", text("Болт"));
    record.set("code", text("Б-8"));
    record.set("weight", integer(7));
    const Uuid row = record.tablePart("lines").addRow().id();
    record.tablePart("lines").findRow(row)->set("count", integer(1));
    record.acceptChanges(SaveStamp{1, Uuid::generateV7(), DateTime::now()});
    Draft draft;
    draft.base = record.toSnapshot();
    draft.commit = Uuid::generateV7();
    record.set("title", text("Болт М8"));
    record.tablePart("lines").findRow(row)->set("count", integer(2));
    draft.changes = record.collectChanges();
    {
        SCOPED_TRACE("переименования ничего не теряют");
        const RestoredDraft restored = restoreDraft(current, draft);
        EXPECT_TRUE(restored.lost.empty());
        EXPECT_EQ(restored.commit, draft.commit);
        EXPECT_EQ(restored.record.descriptor().name, "trade_product");
        EXPECT_EQ(restored.record.get("name"), text("Болт М8"));
        EXPECT_EQ(restored.record.tablePart("rows").rows().at(0).get("quantity"), integer(2));
        // Снимок - такой, каким его прислал бы сервер: поля в нынешнем порядке.
        EXPECT_EQ(restored.base->fields,
                  (std::vector<FieldValue>{{"code", text("Б-8")}, {"name", text("Болт")}}));
    }
    {
        SCOPED_TRACE("о пропавших правках сообщается, остальные на месте");
        record.set("weight", integer(8));
        record.set("size", text("большой"));
        draft.changes = record.collectChanges();
        const RestoredDraft restored = restoreDraft(current, draft);
        const std::string place = "trade_product " + record.id().toString() + ": ";
        EXPECT_EQ(restored.lost,
                  (std::vector<std::string>{place + "size = большой", place + "weight = 8"}));
        EXPECT_EQ(restored.record.get("name"), text("Болт М8"));
        // Неполный пакет сам на сервер не уходит.
        EXPECT_FALSE(restored.commit.has_value());
    }
    {
        SCOPED_TRACE("Record убрали");
        const Schema other = schemaOf({"trade_unit", FieldSet({{"title", FieldType::text()}})});
        EXPECT_THROW(restoreDraft(other, draft), KernelError);
    }
}
