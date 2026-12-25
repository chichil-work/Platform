#include "TemplateDatabase.hpp"
#include "TestDatabase.hpp"
#include "TestSchema.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/storage/RecordStorage.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <future>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace platform::storage;
using platform::kernel::ChangeSet;
using platform::kernel::Commit;
using platform::kernel::Date;
using platform::kernel::DateTime;
using platform::kernel::Decimal;
using platform::kernel::kAdministratorUserId;
using platform::kernel::kSystemUserId;
using platform::kernel::Record;
using platform::kernel::Schema;
using platform::kernel::Uuid;
using platform::kernel::Value;
using platform::kernel::VersionConflict;

namespace {

// Копия шаблона с таблицами тестовой схемы и двумя встроенными пользователями.
class RecordStorageTest : public test::DatabaseTest {
protected:
    const Schema schema_ = test::makeTestSchema();

    void SetUp() override {
        DatabaseTest::SetUp();
        if (IsSkipped()) {
            return;
        }
        const auto postgres = server();
        database_.emplace(server(),
                          test::templateDatabase(*postgres, describeTables(schema_), "two users",
                                                 [this](Connection& base) { saveUsers(base); }));
    }

    Record newRecord(std::string_view name) const { return Record::create(schema_.get(name)); }
    std::unique_ptr<Connection> connect() const { return database_->connect(); }

    // Каждый вызов - отдельное подключение и транзакция, как у разных клиентов.
    std::vector<Record> save(const Commit& commit, const Uuid& user = kSystemUserId) {
        const auto connection = database_->connect();
        const auto transaction = connection->begin();
        std::vector<Record> saved =
            RecordStorage(*transaction, connection->dialect(), schema_).save(commit, user);
        transaction->commit();
        return saved;
    }
    Record save(const ChangeSet& changes, const Uuid& user = kSystemUserId) {
        return save(Commit{Uuid::generateV7(), {changes}}, user).front();
    }
    Record save(const Record& record, const Uuid& user = kSystemUserId) {
        return save(record.collectChanges(), user);
    }

    std::optional<Record> load(std::string_view name, const Uuid& id) {
        const auto connection = database_->connect();
        const auto transaction = connection->begin();
        return RecordStorage(*transaction, connection->dialect(), schema_).load(name, id);
    }
    std::vector<RecordChange> history(std::string_view name, const Uuid& id) {
        const auto connection = database_->connect();
        const auto transaction = connection->begin();
        return RecordStorage(*transaction, connection->dialect(), schema_).history(name, id);
    }
    Record loadVersion(std::string_view name, const Uuid& id, std::int64_t version) {
        const auto connection = database_->connect();
        const auto transaction = connection->begin();
        return RecordStorage(*transaction, connection->dialect(), schema_)
            .loadVersion(name, id, version)
            .value();
    }

    Record savedUnit(const std::string& title) {
        Record unit = newRecord("trade_unit");
        unit.set("title", title);
        return save(unit);
    }
    Record savedProduct(const std::string& title) {
        Record product = newRecord("trade_product");
        product.set("title", title);
        return save(product);
    }

private:
    void saveUsers(Connection& base) const {
        const auto transaction = base.begin();
        RecordStorage records(*transaction, base.dialect(), schema_);
        for (const auto& [id, name] : {std::pair<Uuid, std::string>{kSystemUserId, "Система"},
                                       {kAdministratorUserId, "Администратор"}}) {
            Record user = Record::create(schema_.get("platform_user"), id);
            user.set("name", name);
            records.save(Commit{Uuid::generateV7(), {user.collectChanges()}}, kSystemUserId);
        }
        transaction->commit();
    }

    std::optional<test::TemporaryDatabase> database_;
};

// Товары строк поступления по порядку.
std::vector<Uuid> productsOf(const Record& receipt) {
    std::vector<Uuid> products;
    for (const auto& row : receipt.tablePart("lines").rows()) {
        products.push_back(std::get<Uuid>(row.get("product")));
    }
    return products;
}

} // namespace

TEST_F(RecordStorageTest, KeepsValuesOfAllTypes) {
    Record product = newRecord("trade_product");
    product.set("title", std::string("Болт 'М6' \"оцинк.\"; -- $1 \\"));
    // Пустая строка и отсутствие значения - разное.
    product.set("note", std::string());
    product.set("price", Decimal(-123456789012345, 2));
    product.set("stock", std::numeric_limits<std::int64_t>::min());
    product.set("active", false);
    product.set("expires", Date::parse("0001-01-01").value());
    product.set("checked", DateTime::parse("2026-12-17T10:20:30.000001Z").value());
    product.set("unit", savedUnit("шт").id());
    product.set("acme_discount", Decimal::parse("5.5").value());

    const Record saved = save(product);
    const auto loaded = load("trade_product", product.id());
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->toSnapshot(), saved.toSnapshot());
    EXPECT_EQ(loaded->toSnapshot().fields, product.toSnapshot().fields);
    EXPECT_EQ(loaded->version(), 1);
    EXPECT_FALSE(loaded->isModified());
}

TEST_F(RecordStorageTest, UpdatesOnlyChangesAndKeepsHistory) {
    {
        SCOPED_TRACE("запись и её авторы");
        Record product = savedProduct("Болт");
        const auto created = product.audit().value();
        product.set("price", Decimal(1250, 2));
        product = save(product, kAdministratorUserId);
        product.set("price", Value{});
        product.set("note", std::string("Снят с продажи"));
        product.setDeleted(true);
        save(product, kAdministratorUserId);

        const auto loaded = load("trade_product", product.id());
        ASSERT_TRUE(loaded);
        EXPECT_EQ(loaded->version(), 3);
        EXPECT_TRUE(loaded->isDeleted());
        EXPECT_EQ(loaded->get("title"), Value(std::string("Болт")));
        EXPECT_EQ(loaded->get("price"), Value{});
        EXPECT_EQ(loaded->get("note"), Value(std::string("Снят с продажи")));
        EXPECT_EQ(loaded->audit()->createdBy, kSystemUserId);
        EXPECT_EQ(loaded->audit()->createdAt, created.createdAt);
        EXPECT_EQ(loaded->audit()->updatedBy, kAdministratorUserId);
    }
    {
        SCOPED_TRACE("журнал изменений");
        Record product = savedProduct("Болт");
        product.set("title", std::string("Болт М6"));
        product.set("price", Decimal(1250, 2));
        product = save(product, kAdministratorUserId);
        product.setDeleted(true);
        save(product);

        const std::vector<RecordChange> changes = history("trade_product", product.id());
        ASSERT_EQ(changes.size(), 3U);
        // Значения новой записи лежат в ней самой.
        EXPECT_EQ(changes[0].version, 1);
        EXPECT_TRUE(changes[0].values.empty());
        EXPECT_EQ(changes[1].user, kAdministratorUserId);
        EXPECT_EQ(changes[1].values,
                  (std::vector<ValueChange>{
                      {"trade_product", std::nullopt, "price", std::nullopt, "12.50"},
                      {"trade_product", std::nullopt, "title", "Болт", "Болт М6"},
                  }));
        EXPECT_EQ(changes[2].values,
                  (std::vector<ValueChange>{
                      {"trade_product", std::nullopt, "deleted", "false", "true"},
                  }));
    }
}

TEST_F(RecordStorageTest, SavesTablePartRowsAndOrder) {
    const Uuid bolt = savedProduct("Болт").id();
    const Uuid nut = savedProduct("Гайка").id();
    const Uuid washer = savedProduct("Шайба").id();

    Record receipt = newRecord("trade_receipt");
    receipt.set("date", Date::parse("2026-12-17").value());
    auto& lines = receipt.tablePart("lines");
    const Uuid first = lines.addRow().id();
    const Uuid second = lines.addRow().id();
    const Uuid third = lines.addRow().id();
    lines.findRow(first)->set("product", bolt);
    lines.findRow(second)->set("product", nut);
    lines.findRow(third)->set("product", washer);
    receipt = save(receipt);
    EXPECT_EQ(productsOf(load("trade_receipt", receipt.id()).value()),
              (std::vector<Uuid>{bolt, nut, washer}));

    // Удаление, изменение, перестановка и добавление за одно сохранение.
    auto& changed = receipt.tablePart("lines");
    changed.removeRow(first);
    changed.findRow(second)->set("product", bolt);
    changed.moveRow(third, 0);
    changed.addRow().set("product", nut);
    const Record saved = save(receipt);

    const auto loaded = load("trade_receipt", receipt.id());
    ASSERT_TRUE(loaded);
    EXPECT_EQ(productsOf(*loaded), (std::vector<Uuid>{washer, bolt, nut}));
    EXPECT_EQ(loaded->toSnapshot(), saved.toSnapshot());
}

// Версия записи: чужие изменения не затираются, создание не повторяется, пустые
// изменения версию не меняют.
TEST_F(RecordStorageTest, ChecksVersions) {
    {
        SCOPED_TRACE("чужие изменения");
        Record mine = savedProduct("Болт");
        Record other = load("trade_product", mine.id()).value();
        other.set("title", std::string("Болт М6"));
        save(other);

        mine.set("title", std::string("Болт М8"));
        try {
            save(mine);
            FAIL() << "чужие изменения затёрты";
        } catch (const VersionConflict& conflict) {
            EXPECT_EQ(conflict.expected(), 1);
            EXPECT_EQ(conflict.actual(), 2);
        }
        EXPECT_EQ(load("trade_product", mine.id())->get("title"), Value(std::string("Болт М6")));
    }
    {
        SCOPED_TRACE("повторное создание и записи нет");
        Record unit = newRecord("trade_unit");
        unit.set("title", std::string("шт"));
        save(unit);
        EXPECT_THROW(save(unit), VersionConflict);

        ChangeSet changes = unit.collectChanges();
        changes.id = Uuid::generateV7();
        changes.baseVersion = 5;
        try {
            save(changes);
            FAIL() << "сохранена запись, которой нет";
        } catch (const VersionConflict& conflict) {
            EXPECT_EQ(conflict.actual(), 0);
        }
    }
    {
        SCOPED_TRACE("пустые изменения");
        Record unit = savedUnit("шт");
        unit.set("title", std::string("шт"));
        EXPECT_EQ(save(unit, kAdministratorUserId).version(), 1);
        EXPECT_EQ(load("trade_unit", unit.id())->audit()->updatedBy, kSystemUserId);
    }
}

// Мешают друг другу только сохранения одного и того же.
TEST_F(RecordStorageTest, SimultaneousSavesDoNotMix) {
    {
        SCOPED_TRACE("одна запись");
        const Record product = savedProduct("Болт");
        const auto trySave = [this, product](const std::string& title) {
            Record changed = product;
            changed.set("title", title);
            try {
                save(changed);
                return true;
            } catch (const VersionConflict&) {
                return false;
            }
        };
        auto first = std::async(std::launch::async, trySave, "Болт М6");
        auto second = std::async(std::launch::async, trySave, "Болт М8");
        const bool firstSaved = first.get();
        const bool secondSaved = second.get();
        EXPECT_NE(firstSaved, secondSaved);
        EXPECT_EQ(load("trade_product", product.id())->version(), 2);
    }
    {
        SCOPED_TRACE("один логин");
        // Два одновременных сохранения не заводят двух пользователей с одним логином (D-084).
        const auto newUser = [this] {
            Record user = newRecord("platform_user");
            user.set("name", std::string("Иванов"));
            user.set("login", std::string("ivan"));
            return user;
        };
        // Объявлен раньше транзакции: при неудаче она откатится до того, как ждать второго.
        std::future<std::string> second;
        const auto connection = connect();
        const auto transaction = connection->begin();
        RecordStorage(*transaction, connection->dialect(), schema_)
            .save(Commit{Uuid::generateV7(), {newUser().collectChanges()}}, kSystemUserId);
        // Путь ошибки или пусто, если сохранился.
        second = std::async(std::launch::async, [this, user = newUser()] {
            try {
                save(user);
                return std::string();
            } catch (const ValidationFailed& failure) {
                return failure.errors().at(0).path;
            }
        });
        // Первый ещё не зафиксирован, и второй его ждёт.
        EXPECT_EQ(second.wait_for(std::chrono::milliseconds(500)), std::future_status::timeout);
        transaction->commit();
        EXPECT_EQ(second.get(), "login");
    }
    {
        SCOPED_TRACE("документ и товар, на который он ссылается");
        // Пока документ не сохранён до конца, сам товар можно менять.
        Record product = savedProduct("Болт");
        Record receipt = newRecord("trade_receipt");
        receipt.set("date", Date::parse("2026-12-17").value());
        receipt.tablePart("lines").addRow().set("product", product.id());

        const auto receiptConnection = connect();
        const auto receiptTransaction = receiptConnection->begin();
        RecordStorage(*receiptTransaction, receiptConnection->dialect(), schema_)
            .save(Commit{Uuid::generateV7(), {receipt.collectChanges()}}, kSystemUserId);
        // Проверка ссылки блокирует строку товара от удаления до конца транзакции.
        receiptTransaction->checkReferences();

        const auto productConnection = connect();
        const auto productTransaction = productConnection->begin();
        productTransaction->execute("SET LOCAL lock_timeout = '100ms'");
        product.set("title", std::string("Болт М6"));
        EXPECT_NO_THROW(
            RecordStorage(*productTransaction, productConnection->dialect(), schema_)
                .save(Commit{Uuid::generateV7(), {product.collectChanges()}}, kSystemUserId));
    }
}

// Обязательные поля. Обязательное поле могло появиться, когда запись уже была: пометить
// её на удаление можно и так.
TEST_F(RecordStorageTest, RequiresMandatoryFieldsExceptForDeletionMark) {
    {
        SCOPED_TRACE("новая запись");
        Record receipt = newRecord("trade_receipt");
        receipt.tablePart("lines").addRow();
        try {
            save(receipt);
            FAIL() << "сохранена незаполненная запись";
        } catch (const ValidationFailed& failure) {
            ASSERT_EQ(failure.errors().size(), 2U);
            EXPECT_EQ(failure.errors()[0].path, "date");
            EXPECT_EQ(failure.errors()[1].path, "lines[1].product");
        }
        EXPECT_FALSE(load("trade_receipt", receipt.id()));
    }
    {
        SCOPED_TRACE("пометка на удаление");
        const Uuid id = savedProduct("Болт").id();
        connect()->execute(
            {"UPDATE trade_product SET title = NULL WHERE id = '" + id.toString() + "'"});

        Record product = load("trade_product", id).value();
        product.setDeleted(true);
        product = save(product);
        EXPECT_TRUE(load("trade_product", id)->isDeleted());
        product.setDeleted(false);
        product = save(product);
        EXPECT_FALSE(load("trade_product", id)->isDeleted());

        product.set("price", Decimal(1250, 2));
        EXPECT_THROW(save(product), ValidationFailed);
    }
}

// Правила platform_user проверяются и без проверки обязательных полей (D-026, D-065).
TEST_F(RecordStorageTest, ProtectsUsers) {
    Record administrator = load("platform_user", kAdministratorUserId).value();
    administrator.setDeleted(true);
    EXPECT_THROW(save(administrator), ValidationFailed);
    EXPECT_FALSE(load("platform_user", kAdministratorUserId)->isDeleted());

    administrator = load("platform_user", kAdministratorUserId).value();
    administrator.set("login", std::string("admin"));
    save(administrator);
    Record user = newRecord("platform_user");
    user.set("name", std::string("Иванов"));
    user.set("login", std::string("ADMIN"));
    EXPECT_THROW(save(user), ValidationFailed);
    user.set("login", std::string("ivanov"));
    EXPECT_NO_THROW(save(user));
    // Свой логин не мешает.
    administrator = load("platform_user", kAdministratorUserId).value();
    administrator.set("name", std::string("Главный"));
    EXPECT_NO_THROW(save(administrator));
}

TEST_F(RecordStorageTest, CommitSavesAllOrNothing) {
    {
        SCOPED_TRACE("пакет");
        Record unit = newRecord("trade_unit");
        unit.set("title", std::string("шт"));
        Record product = newRecord("trade_product");
        product.set("title", std::string("Болт"));
        product.set("unit", unit.id());
        const Commit commit{Uuid::generateV7(), {unit.collectChanges(), product.collectChanges()}};
        const std::vector<Record> saved = save(commit);
        ASSERT_EQ(saved.size(), 2U);
        EXPECT_EQ(saved[1].id(), product.id());
        EXPECT_EQ(saved[0].audit()->updatedAt, saved[1].audit()->updatedAt);
        EXPECT_EQ(history("trade_unit", unit.id()).at(0).commit, commit.id);
        EXPECT_EQ(history("trade_product", product.id()).at(0).commit, commit.id);

        // Товар сохраняется раньше поступления, но поступление не заполнено: не сохраняется ничего.
        Record changed = saved[1];
        changed.set("title", std::string("Болт М6"));
        EXPECT_THROW(
            save(Commit{Uuid::generateV7(),
                        {newRecord("trade_receipt").collectChanges(), changed.collectChanges()}}),
            ValidationFailed);
        EXPECT_EQ(load("trade_product", product.id())->get("title"), Value(std::string("Болт")));

        EXPECT_THROW(
            save(Commit{Uuid::generateV7(), {changed.collectChanges(), changed.collectChanges()}}),
            StorageError);
    }
    {
        SCOPED_TRACE("неизвестный автор и ссылка в никуда");
        Record product = newRecord("trade_product");
        product.set("title", std::string("Болт"));
        EXPECT_THROW(save(product, Uuid{}), StorageError);
        EXPECT_THROW(save(product, Uuid::generateV7()), StorageError);

        product.set("unit", Uuid::generateV7());
        EXPECT_THROW(save(product), StorageError);
        EXPECT_FALSE(load("trade_product", product.id()));
    }
}

TEST_F(RecordStorageTest, LoadsAndRevertsOldVersion) {
    const Uuid bolt = savedProduct("Болт").id();
    const Uuid nut = savedProduct("Гайка").id();
    Record receipt = newRecord("trade_receipt");
    receipt.set("date", Date::parse("2026-12-17").value());
    const Uuid first = receipt.tablePart("lines").addRow().id();
    const Uuid second = receipt.tablePart("lines").addRow().id();
    const Uuid third = receipt.tablePart("lines").addRow().id();
    for (const Uuid& row : {first, second, third}) {
        receipt.tablePart("lines").findRow(row)->set("product", bolt);
    }
    const Record version1 = save(receipt);

    receipt = version1;
    receipt.tablePart("lines").removeRow(first);
    const Record version2 = save(receipt);

    receipt = version2;
    receipt.set("date", Date::parse("2026-12-18").value());
    receipt.setDeleted(true);
    receipt.tablePart("lines").findRow(second)->set("product", nut);
    receipt.tablePart("lines").moveRow(third, 0);
    receipt.tablePart("lines").addRow().set("product", nut);
    save(receipt);

    // Удаление первой строки не меняет номера остальных: в журнале только она сама.
    EXPECT_EQ(history("trade_receipt", receipt.id()).at(1).values.size(), 2U);
    EXPECT_EQ(loadVersion("trade_receipt", receipt.id(), 1).toSnapshot(), version1.toSnapshot());
    EXPECT_EQ(loadVersion("trade_receipt", receipt.id(), 2).toSnapshot(), version2.toSnapshot());

    // Вернуть версию - обычное сохранение: появляется версия 4 со старыми значениями.
    Record current = load("trade_receipt", receipt.id()).value();
    current.revertTo(version1.toSnapshot());
    const Record reverted = save(current);
    EXPECT_EQ(reverted.version(), 4);
    EXPECT_EQ(reverted.toSnapshot().fields, version1.toSnapshot().fields);
    EXPECT_EQ(reverted.toSnapshot().tableParts, version1.toSnapshot().tableParts);
    EXPECT_EQ(load("trade_receipt", receipt.id())->toSnapshot(), reverted.toSnapshot());
}
