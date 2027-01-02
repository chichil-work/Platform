#pragma once

#include "InfobaseManager.hpp"
#include "PlatformServerModule.hpp"
#include "PlatformUpdates.hpp"
#include "SameModules.hpp"
#include "TestDatabase.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/storage/Reorganization.hpp>

#include <algorithm>
#include <exception>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace platform::server::test {

// Свой список информационных баз в каждом тесте. После теста все они удаляются.
class InfobaseTest : public storage::test::DatabaseTest {
protected:
    using Updates = std::vector<storage::ModuleUpdates>;

    // Управление одним и тем же списком, но с разными версиями модулей. Без schema в базах только
    // служебные таблицы. Модуль platform схемы и без updates получает встроенных пользователей.
    InfobaseManager manager(kernel::Schema schema = kernel::SchemaBuilder().build(),
                            Updates updates = {}) {
        const bool hasPlatform = schema.find(kernel::PlatformUser::kRecordName) != nullptr;
        if (hasPlatform &&
            std::none_of(updates.begin(), updates.end(), [](const storage::ModuleUpdates& module) {
                return module.module == "platform";
            })) {
            // Без insert: GCC 13 видит в его перераспределении памяти мнимый нулевой указатель.
            Updates all(updates.size() + 1);
            all.front() = platformUpdates();
            std::move(updates.begin(), updates.end(), all.begin() + 1);
            updates = std::move(all);
        }
        Configuration configuration{std::move(schema), std::move(updates)};
        if (hasPlatform) {
            static const PlatformServerModule platformModule{};
            configuration.handlers = {&platformModule};
        }
        return manager(std::move(configuration));
    }

    // Готовая конфигурация, например из configurationOf().
    InfobaseManager manager(Configuration configuration) {
        return manager(std::make_unique<SameModules>(std::move(configuration)));
    }

    // У каждой базы свой набор модулей.
    InfobaseManager manager(std::unique_ptr<const InfobaseModules> modules,
                            const std::string& delivery = {}) {
        return InfobaseManager(server(), std::move(modules), catalog_, delivery);
    }

    std::string query(const std::string& infobase, const std::string& sql) {
        const auto connection = server()->connect("infobase_" + infobase);
        return connection->begin()->query(sql).at(0).at(0).value_or("NULL");
    }

    void execute(const std::string& infobase, const std::string& sql) {
        server()->connect("infobase_" + infobase)->execute({sql});
    }

    void TearDown() override {
        if (IsSkipped()) {
            return;
        }
        try {
            if (!server()->databaseExists(catalog_)) {
                return;
            }
            for (const Infobase& infobase : manager().list()) {
                if (server()->databaseExists(infobase.database)) {
                    server()->dropDatabase(infobase.database);
                }
            }
            server()->dropDatabase(catalog_);
        } catch (const std::exception& error) {
            ADD_FAILURE() << "базы теста не удалены: " << error.what();
        }
    }

    // Record trade_product с такими полями и служебный модуль platform.
    static kernel::Schema productSchema(std::vector<kernel::FieldDescriptor> fields) {
        kernel::SchemaBuilder builder;
        kernel::addModule(builder, kernel::PlatformModule());
        builder.addModule({"trade", {"platform"}});
        builder.addRecord("trade", {"trade_product", kernel::FieldSet(std::move(fields))});
        return std::move(builder).build();
    }

    // Товар с наименованием и ценой.
    static kernel::Schema firstVersion() {
        return productSchema(
            {{"title", kernel::FieldType::text()}, {"price", kernel::FieldType::decimal(15, 2)}});
    }

    // Товар "Болт" по 12.50 от имени Системы. Таблица trade_product должна быть.
    void addBolt(const std::string& infobase) {
        execute(infobase, "INSERT INTO trade_product (id, version, deleted, created_by, "
                          "created_at, updated_by, updated_at, title, price) VALUES "
                          "('00000000-0000-7000-8000-000000000001', 1, false, "
                          "'00000000-0000-8000-8000-000000000003', now(), "
                          "'00000000-0000-8000-8000-000000000003', now(), 'Болт', 12.50)");
    }

    // Имя, которого точно нет у других тестов и запусков.
    const std::string name_ = storage::test::uniqueDatabaseName();
    // Служебная база со списком.
    const std::string catalog_ = storage::test::uniqueDatabaseName();
};

} // namespace platform::server::test
