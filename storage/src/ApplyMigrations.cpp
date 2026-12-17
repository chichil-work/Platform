#include "MigrationStepInfo.hpp"
#include "Overloaded.hpp"
#include "ValidateMigrations.hpp"
#include <platform/storage/ApplyMigrations.hpp>
#include <platform/storage/StorageError.hpp>

#include <cstddef>
#include <map>
#include <utility>
#include <variant>

namespace platform::storage {

namespace {

struct PendingStep {
    std::string id;
    // Для отчёта и ошибок: "trade/0002 rename_price".
    std::string title;
    std::string checksum;
    const MigrationStep* step;
};

TableDefinition journalTable() {
    // Длины с запасом: имя модуля не длиннее 16 символов.
    constexpr std::size_t kIdLength = 40;
    constexpr std::size_t kChecksumLength = 16;

    ColumnDefinition id{"id", {ColumnKind::String, 0, 0, kIdLength}};
    id.notNull = true;
    id.primaryKey = true;
    ColumnDefinition name{"name", {ColumnKind::String, 0, 0, kernel::kMaxNameLength}};
    name.notNull = true;
    ColumnDefinition checksum{"checksum", {ColumnKind::String, 0, 0, kChecksumLength}};
    checksum.notNull = true;
    ColumnDefinition appliedAt{"applied_at", {ColumnKind::DateTime}};
    appliedAt.notNull = true;
    return {kMigrationJournalTable,
            {std::move(id), std::move(name), std::move(checksum), std::move(appliedAt)}};
}

void executeAll(Transaction& transaction, const std::vector<std::string>& statements) {
    for (const std::string& statement : statements) {
        transaction.execute(statement);
    }
}

// Контрольные суммы выполненных шагов по их id.
std::map<std::string, std::string> readJournal(Transaction& transaction) {
    std::map<std::string, std::string> journal;
    const auto rows =
        transaction.query(std::string("SELECT id, checksum FROM ") + kMigrationJournalTable);
    for (const Transaction::Row& row : rows) {
        journal.emplace(row.at(0).value(), row.at(1).value());
    }
    return journal;
}

// Сверяет шаги с журналом и возвращает невыполненные.
std::vector<PendingStep> findPendingSteps(std::map<std::string, std::string> journal,
                                          const std::vector<ModuleMigrations>& modules,
                                          DatabaseEngine engine) {
    std::vector<PendingStep> pending;
    for (const ModuleMigrations& migrations : modules) {
        for (const MigrationStep& step : migrations.steps) {
            std::string id = detail::stepId(migrations.module, step.number);
            std::string checksum = detail::stepChecksum(step, engine);
            const auto applied = journal.find(id);
            if (applied == journal.end()) {
                std::string title = id + " " + step.name;
                pending.push_back({std::move(id), std::move(title), std::move(checksum), &step});
                continue;
            }
            if (applied->second != checksum) {
                throw StorageError("Шаг " + id +
                                   " изменён после выполнения. Верните его и добавьте новый шаг");
            }
            journal.erase(applied);
        }
    }
    if (!journal.empty()) {
        throw StorageError("В базе выполнен шаг " + journal.begin()->first +
                           ", которого нет на сервере: база новее или удалён модуль");
    }
    return pending;
}

std::vector<std::string> toSql(const MigrationOperation& operation, const SqlDialect& dialect) {
    using Statements = std::vector<std::string>;
    return std::visit(
        detail::Overloaded{
            [&](const CreateTables& create) {
                std::vector<TableDefinition> tables;
                tables.reserve(create.tables.size());
                for (const TableDefinition& table : create.tables) {
                    tables.push_back(withServiceColumns(table));
                }
                return dialect.createTables(tables);
            },
            [&](const DropTable& drop) { return dialect.dropTable(drop.table); },
            [&](const AddColumn& add) { return dialect.addColumn(add.table, add.column); },
            [&](const RenameColumn& rename) {
                return dialect.renameColumn(rename.table, rename.column, rename.newName);
            },
            [&](const ChangeColumnType& change) {
                return dialect.changeColumnType(change.table, change.column, change.to);
            },
            [&](const DropColumn& drop) { return dialect.dropColumn(drop.table, drop.column); },
            // Наличие варианта уже проверил validateMigrations.
            [&](const ExecuteSql& execute) {
                return Statements{*detail::findSql(execute, dialect.engine())};
            },
        },
        operation);
}

// Имена уже проверил validateMigrations, кавычек в них нет.
std::int64_t countValues(Transaction& transaction, const std::string& table,
                         const std::string& expression) {
    const auto rows = transaction.query("SELECT count(" + expression + ") FROM \"" + table + "\"");
    return std::stoll(rows.at(0).at(0).value());
}

// Вызывается перед операцией, пока данные ещё на месте.
void reportLoss(Transaction& transaction, const PendingStep& pending,
                const MigrationOperation& operation, std::vector<DataLoss>& losses) {
    DataLoss loss{pending.title, {}, {}, 0};
    if (const auto* column = std::get_if<DropColumn>(&operation)) {
        loss.table = column->table;
        loss.column = column->column;
        loss.count = countValues(transaction, column->table, "\"" + column->column + "\"");
    } else if (const auto* table = std::get_if<DropTable>(&operation)) {
        loss.table = table->table;
        loss.count = countValues(transaction, table->table, "*");
    }
    if (loss.count > 0) {
        losses.push_back(std::move(loss));
    }
}

// История переименованного поля остаётся с ним. Удалённое поле или таблица получают в журнале
// пометку шага: новое поле с тем же именем не получит чужую историю.
// Имена уже проверил validateMigrations, кавычек в них нет.
void updateChangeJournal(Transaction& transaction, const PendingStep& pending,
                         const MigrationOperation& operation) {
    const std::string values = std::string("UPDATE ") + kChangeValueTable + " SET ";
    const auto where = [](const std::string& table, const std::string& column) {
        return " WHERE \"table_name\" = '" + table + "' AND \"column_name\" = '" + column + "'";
    };
    std::vector<std::string> statements;
    if (const auto* rename = std::get_if<RenameColumn>(&operation)) {
        statements.push_back(values + "\"column_name\" = '" + rename->newName + "'" +
                             where(rename->table, rename->column));
    } else if (const auto* column = std::get_if<DropColumn>(&operation)) {
        statements.push_back(values + "\"column_name\" = '" + column->column + " (" + pending.id +
                             ")'" + where(column->table, column->column));
    } else if (const auto* table = std::get_if<DropTable>(&operation)) {
        const std::string marked = "'" + table->table + " (" + pending.id + ")'";
        statements.push_back(values + "\"table_name\" = " + marked + " WHERE \"table_name\" = '" +
                             table->table + "'");
        statements.push_back(std::string("UPDATE ") + kChangeTable + " SET \"record\" = " + marked +
                             " WHERE \"record\" = '" + table->table + "'");
    }
    // В служебной базе журнала нет.
    if (!statements.empty() && transaction.tableExists(kChangeValueTable)) {
        executeAll(transaction, statements);
    }
}

void applyStep(Transaction& transaction, const SqlDialect& dialect, const PendingStep& pending,
               std::vector<DataLoss>& losses) {
    for (const MigrationOperation& operation : pending.step->operations) {
        reportLoss(transaction, pending, operation, losses);
        executeAll(transaction, toSql(operation, dialect));
        updateChangeJournal(transaction, pending, operation);
        // Пока ссылки новых строк не проверены, PostgreSQL не даёт менять их таблицу.
        transaction.checkReferences();
    }
    // Значения без кавычек внутри: это проверенные имена и шестнадцатеричные цифры.
    transaction.execute(std::string("INSERT INTO ") + kMigrationJournalTable +
                        " (id, name, checksum, applied_at) VALUES ('" + pending.id + "', '" +
                        pending.step->name + "', '" + pending.checksum + "', CURRENT_TIMESTAMP)");
}

} // namespace

MigrationReport applyMigrations(Transaction& transaction, const SqlDialect& dialect,
                                const std::vector<ModuleMigrations>& modules) {
    detail::validateMigrations(modules, dialect.engine());

    // Журнал читается под блокировкой: иначе два сервера выполнили бы одни и те же шаги.
    transaction.lockDatabase();
    if (!transaction.tableExists(kMigrationJournalTable)) {
        executeAll(transaction, dialect.createTables({journalTable()}));
    }

    MigrationReport report;
    for (const PendingStep& pending :
         findPendingSteps(readJournal(transaction), modules, dialect.engine())) {
        try {
            applyStep(transaction, dialect, pending, report.losses);
        } catch (const StorageError& error) {
            throw StorageError("Шаг " + pending.title + ": " + error.what());
        }
        report.applied.push_back(pending.title);
    }
    return report;
}

std::map<std::string, std::string> stepChecksums(const std::vector<ModuleMigrations>& modules,
                                                 DatabaseEngine engine) {
    std::map<std::string, std::string> checksums;
    for (const ModuleMigrations& migrations : modules) {
        for (const MigrationStep& step : migrations.steps) {
            checksums.emplace(detail::stepId(migrations.module, step.number),
                              detail::stepChecksum(step, engine));
        }
    }
    return checksums;
}

} // namespace platform::storage
