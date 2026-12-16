#include "MigrationStepInfo.hpp"
#include "ValidateMigrations.hpp"

#include <platform/storage/StorageError.hpp>

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

using namespace platform::storage;
using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::storage::detail::stepChecksum;
using platform::storage::detail::stepId;

namespace {

constexpr DatabaseEngine kEngine = DatabaseEngine::PostgreSql;

const ColumnType kShort{ColumnKind::String, 0, 0, 50};
const ColumnType kLong{ColumnKind::String, 0, 0, 100};
const ColumnType kText{ColumnKind::Text};
const ColumnType kInteger{ColumnKind::Integer};
const ColumnType kMoney{ColumnKind::Decimal, 15, 2};

void validate(const std::vector<ModuleMigrations>& modules) {
    detail::validateMigrations(modules, kEngine);
}

// Один шаг модуля acme с одной операцией.
void validateOperation(MigrationOperation operation) {
    validate({{"acme", {{1, "step", {std::move(operation)}}}}});
}

MigrationStep simpleStep(int number) {
    return {number, "step", {DropTable{"trade_unit"}}};
}

} // namespace

TEST(MigrationValidation, AcceptsOwnTablesAndOwnColumnsInForeignTables) {
    EXPECT_NO_THROW(validateOperation(CreateTables{{recordTable("acme_route", FieldSet())}}));
    EXPECT_NO_THROW(
        validateOperation(CreateTables{{tablePartTable("trade_receipt", "acme_notes", FieldSet())}}));
    EXPECT_NO_THROW(
        validateOperation(AddColumn{"acme_route", fieldColumn({"title", FieldType::text()})}));
    EXPECT_NO_THROW(validateOperation(
        AddColumn{"trade_product", fieldColumn({"acme_discount", FieldType::decimal(5, 2)})}));
    EXPECT_NO_THROW(validateOperation(RenameColumn{"trade_product", "acme_old", "acme_new"}));
    EXPECT_NO_THROW(validateOperation(DropColumn{"trade_receipt__lines", "acme_note"}));
}

TEST(MigrationValidation, RejectsForeignTablesAndColumns) {
    const std::vector<MigrationOperation> foreign = {
        CreateTables{{recordTable("trade_route", FieldSet())}},
        DropTable{"trade_product"},
        DropTable{"trade_receipt__lines"},
        AddColumn{"trade_product", fieldColumn({"discount", FieldType::decimal(5, 2)})},
        RenameColumn{"trade_product", "price", "acme_price"},
        RenameColumn{"trade_product", "acme_price", "price"},
        ChangeColumnType{"trade_product", "title", kShort, kLong},
        DropColumn{"trade_product", "price"},
    };
    for (std::size_t i = 0; i < foreign.size(); ++i) {
        EXPECT_THROW(validateOperation(foreign[i]), StorageError) << "операция " << i;
    }
}

TEST(MigrationValidation, RejectsInvalidNames) {
    EXPECT_THROW(validateOperation(DropTable{"acme_Route"}), StorageError);
    EXPECT_THROW(validateOperation(DropTable{"acme_route__"}), StorageError);
    EXPECT_THROW(validateOperation(DropTable{"acme_a__b__c"}), StorageError);
    EXPECT_THROW(validateOperation(DropTable{"acme_" + std::string(60, 'a')}), StorageError);
    EXPECT_THROW(validateOperation(DropColumn{"acme_route", "a\"b"}), StorageError);
    EXPECT_THROW(validateOperation(DropColumn{"acme_route", "a'b"}), StorageError);
}

TEST(MigrationValidation, AllowsOnlyLosslessTypeChanges) {
    const auto change = [](const ColumnType& from, const ColumnType& to) {
        validateOperation(ChangeColumnType{"acme_route", "title", from, to});
    };
    EXPECT_NO_THROW(change(kShort, kLong));
    EXPECT_NO_THROW(change(kShort, kText));
    EXPECT_NO_THROW(change(kInteger, kMoney));
    EXPECT_NO_THROW(change(kMoney, {ColumnKind::Decimal, 17, 4}));

    EXPECT_THROW(change(kLong, kShort), StorageError);
    EXPECT_THROW(change(kText, kLong), StorageError);
    EXPECT_THROW(change(kMoney, kInteger), StorageError);
    EXPECT_THROW(change(kMoney, {ColumnKind::Decimal, 15, 1}), StorageError);
    // Дробных цифр больше, но целых меньше.
    EXPECT_THROW(change(kMoney, {ColumnKind::Decimal, 15, 4}), StorageError);
    EXPECT_THROW(change(kMoney, kMoney), StorageError);
    EXPECT_THROW(change({ColumnKind::DateTime}, {ColumnKind::Date}), StorageError);
}

TEST(MigrationValidation, RequiresSqlForEngine) {
    EXPECT_NO_THROW(validateOperation(ExecuteSql{{{kEngine, "SELECT 1"}}}));
    EXPECT_THROW(validateOperation(ExecuteSql{}), StorageError);
    EXPECT_THROW(validateOperation(ExecuteSql{{{kEngine, ""}}}), StorageError);
}

TEST(MigrationValidation, RequiresConsecutiveNumbers) {
    EXPECT_NO_THROW(validate({{"trade", {simpleStep(1), simpleStep(2)}}}));
    EXPECT_THROW(validate({{"trade", {simpleStep(0)}}}), StorageError);
    EXPECT_THROW(validate({{"trade", {simpleStep(2)}}}), StorageError);
    EXPECT_THROW(validate({{"trade", {simpleStep(1), simpleStep(1)}}}), StorageError);
    EXPECT_THROW(validate({{"trade", {simpleStep(1), simpleStep(3)}}}), StorageError);
}

TEST(MigrationValidation, RejectsBadStepsAndModules) {
    EXPECT_THROW(validate({{"trade", {{1, "step", {}}}}}), StorageError);
    EXPECT_THROW(validate({{"trade", {{1, "it's", {DropTable{"trade_unit"}}}}}}), StorageError);
    EXPECT_THROW(validate({{"Trade", {}}}), StorageError);
    EXPECT_THROW(validate({{"trade_extra", {}}}), StorageError);
    EXPECT_THROW(validate({{"trade", {}}, {"trade", {}}}), StorageError);
}

TEST(MigrationValidation, ChecksRequiredSteps) {
    const auto acmeAfter = [](const std::string& module, int number) {
        MigrationStep step{1, "step", {DropTable{"acme_route"}}};
        step.after = {{module, number}};
        return ModuleMigrations{"acme", {step}};
    };
    const ModuleMigrations trade{"trade", {simpleStep(1)}};
    EXPECT_NO_THROW(validate({trade, acmeAfter("trade", 1)}));
    EXPECT_THROW(validate({trade, acmeAfter("trade", 2)}), StorageError);
    EXPECT_THROW(validate({trade, acmeAfter("stock", 1)}), StorageError);
    // Зависимость должна идти раньше.
    EXPECT_THROW(validate({acmeAfter("trade", 1), trade}), StorageError);
}

TEST(MigrationStep, IdIsSortable) {
    EXPECT_EQ(stepId("trade", 2), "trade/0002");
    EXPECT_EQ(stepId("trade", 12345), "trade/12345");
}

// Суммы хранятся в базах. Если этот тест упал, все существующие базы перестанут открываться:
// исправлять нужно код, а не число.
TEST(MigrationStep, ChecksumNeverChanges) {
    const MigrationStep step{
        1,
        "step",
        {AddColumn{"trade_product", fieldColumn({"weight", FieldType::decimal(10, 3)})},
         RenameColumn{"trade_product", "price", "base_price"}}};
    EXPECT_EQ(stepChecksum(step, kEngine), "ec28ef722fce188c");
}

TEST(MigrationStep, ChecksumDependsOnOperations) {
    MigrationStep step = simpleStep(1);
    const std::string original = stepChecksum(step, kEngine);
    step.operations = {DropTable{"trade_product"}};
    EXPECT_NE(stepChecksum(step, kEngine), original);
}
