#pragma once

#include "InfobaseManager.hpp"
#include "TestDatabase.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/storage/Migration.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <exception>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace platform::server::test {

// Свой список информационных баз в каждом тесте. После теста все они удаляются.
class InfobaseTest : public storage::test::DatabaseTest {
protected:
    using Migrations = std::vector<storage::ModuleMigrations>;

    // Управление одним и тем же списком, но с разными версиями модулей.
    // Без schema таблицы ни с чем не сверяются.
    InfobaseManager manager(Migrations migrations,
                            kernel::Schema schema = kernel::SchemaBuilder().build()) {
        return InfobaseManager(server(), {std::move(schema), std::move(migrations)}, catalog_);
    }

    std::string query(const std::string& infobase, const std::string& sql) {
        const auto connection = server()->connect("infobase_" + infobase);
        return connection->begin()->query(sql).at(0).at(0).value_or("NULL");
    }

    void TearDown() override {
        if (IsSkipped()) {
            return;
        }
        try {
            if (!server()->databaseExists(catalog_)) {
                return;
            }
            for (const Infobase& infobase : manager({}).list()) {
                if (server()->databaseExists(infobase.database)) {
                    server()->dropDatabase(infobase.database);
                }
            }
            server()->dropDatabase(catalog_);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
        }
    }

    // Первая версия модуля: товар с ценой и одной записью.
    static Migrations firstVersion() {
        storage::ColumnDefinition title{"title", {storage::ColumnKind::Text}};
        storage::ColumnDefinition price{"price", {storage::ColumnKind::Decimal, 15, 2}};
        return {
            {"trade",
             {{1,
               "create_tables",
               {storage::CreateTables{{{"trade_product", {title, price}}}},
                storage::ExecuteSql{{{storage::DatabaseEngine::PostgreSql,
                                      "INSERT INTO trade_product VALUES ('Болт', 12.50)"}}}}}}}};
    }

    template <typename Operation>
    static Migrations withStep(std::string name, Operation operation) {
        Migrations migrations = firstVersion();
        storage::MigrationStep step{2, std::move(name), {}};
        step.operations.emplace_back(std::move(operation));
        migrations[0].steps.push_back(std::move(step));
        return migrations;
    }

    // Record trade_product с такими полями и служебный модуль platform.
    static kernel::Schema productSchema(std::vector<kernel::FieldDescriptor> fields) {
        kernel::SchemaBuilder builder;
        kernel::addPlatformModule(builder);
        builder.addModule({"trade", {"platform"}});
        builder.addRecord("trade", {"trade_product", kernel::FieldSet(std::move(fields))});
        return std::move(builder).build();
    }

    // Шаги, создающие все таблицы такой схемы.
    static Migrations createTablesOf(const kernel::Schema& schema) {
        Migrations migrations;
        for (const kernel::ModuleDescriptor& module : schema.modules()) {
            storage::CreateTables create;
            for (const storage::TableDefinition& table : storage::describeTables(schema)) {
                if (kernel::hasModulePrefix(table.name, module.name)) {
                    create.tables.push_back(table);
                }
            }
            storage::MigrationStep step{1, "create_tables", {}};
            step.operations.emplace_back(std::move(create));
            storage::ModuleMigrations steps{module.name, {}};
            steps.steps.push_back(std::move(step));
            migrations.push_back(std::move(steps));
        }
        return migrations;
    }

    // Имя, которого точно нет у других тестов и запусков.
    const std::string name_ = storage::test::uniqueDatabaseName();

private:
    const std::string catalog_ = storage::test::uniqueDatabaseName();
};

} // namespace platform::server::test
