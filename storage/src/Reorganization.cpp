#include "FieldTypeText.hpp"
#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/Reorganization.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <exception>
#include <map>
#include <set>
#include <string_view>
#include <utility>

namespace platform::storage {

namespace {

// Журнал шагов миграций сборок до 2.10.
constexpr const char* kStepJournalTable = "platform__migration";

// Строковая константа SQL.
std::string quoteText(std::string_view text) {
    std::string result = "'";
    for (const char symbol : text) {
        if (symbol == '\'') {
            result += '\'';
        }
        result += symbol;
    }
    result += '\'';
    return result;
}

// Имя таблицы или колонки в SQL. Имена из базы могут быть любыми.
std::string quoteName(std::string_view name) {
    std::string result = "\"";
    for (const char symbol : name) {
        if (symbol == '"') {
            result += '"';
        }
        result += symbol;
    }
    result += '"';
    return result;
}

template <typename Item>
const Item* findByName(const std::vector<Item>& items, std::string_view name) {
    const auto found = std::find_if(items.begin(), items.end(),
                                    [name](const Item& item) { return item.name == name; });
    return found != items.end() ? &*found : nullptr;
}

std::string joined(const std::vector<std::string>& names) {
    std::string text;
    for (const std::string& name : names) {
        text += (text.empty() ? "" : ", ") + name;
    }
    return text;
}

// Цепочка прежних имён одного объекта: каждое прежнее связано с текущим.
void addHints(std::vector<RenameHint>& hints, const std::string& scope,
              const std::vector<std::string>& previousNames, const std::string& name) {
    for (const std::string& previous : previousNames) {
        hints.push_back({scope, previous, name});
    }
}

void addFieldHints(std::vector<RenameHint>& hints, const std::string& table,
                   const kernel::FieldSet& fields) {
    for (const kernel::FieldDescriptor& field : fields.all()) {
        addHints(hints, table, field.previousNames, field.name);
    }
}

void validate(const Target& target) {
    std::set<std::string> modules;
    for (const ModuleUpdates& module : target.modules) {
        const std::string place = "Модуль \"" + module.module + "\": ";
        if (!kernel::isValidModuleName(module.module) || !modules.insert(module.module).second) {
            throw StorageError(place + "неверное или повторное имя");
        }
        if (module.version < 1) {
            throw StorageError(place + "версия должна быть не меньше 1");
        }
        std::set<std::string> handlers;
        for (const UpdateHandler& handler : module.handlers) {
            const std::string title = place + "обработчик \"" + handler.name + "\" ";
            if (!kernel::isValidName(handler.name) || !handlers.insert(handler.name).second) {
                throw StorageError(title + "с неверным или повторным именем");
            }
            if (handler.version < 1 || handler.version > module.version) {
                throw StorageError(title + "для версии " + std::to_string(handler.version) +
                                   ", а версия модуля " + std::to_string(module.version));
            }
            if (!handler.run) {
                throw StorageError(title + "без кода");
            }
        }
    }
}

// Реорганизация одной базы. Таблицы базы перечитываются после каждого этапа.
class Reorganizer {
public:
    Reorganizer(Transaction& transaction, const SqlDialect& dialect, const Target& target)
        : transaction_(transaction), dialect_(dialect), target_(target) {}

    ReorganizationReport run() {
        ensureServiceTables();
        recordHints();
        hasJournal_ = transaction_.tableExists(kChangeValueTable);
        renameTables();
        createTables();
        // Изменения колонок одной таблицы не трогают колонки других.
        const std::vector<TableDefinition> actual = transaction_.readTables();
        for (const TableDefinition& table : target_.tables) {
            reorganizeColumns(table, *findByName(actual, table.name));
        }
        dropTables();
        runHandlers();

        std::vector<std::string> modules;
        for (const ModuleUpdates& module : target_.modules) {
            modules.push_back(module.module);
        }
        report_.differences = compareTables(target_.tables, modules, transaction_.readTables());
        return std::move(report_);
    }

private:
    void execute(const std::vector<std::string>& statements) {
        if (statements.empty()) {
            return;
        }
        for (const std::string& statement : statements) {
            transaction_.execute(statement);
        }
        // Пока ссылки новых строк не проверены, PostgreSQL не даёт менять их таблицу.
        transaction_.checkReferences();
    }

    void act(std::string action) { report_.actions.push_back(std::move(action)); }

    std::int64_t count(const std::string& table, const std::string& condition) {
        const auto rows = transaction_.query("SELECT count(*) FROM " + quoteName(table) +
                                             (condition.empty() ? "" : " WHERE " + condition));
        return std::stoll(rows.at(0).at(0).value());
    }

    std::int64_t countValues(const std::string& table, const std::string& column) {
        return count(table, quoteName(column) + " IS NOT NULL");
    }

    // Таблица модулей target, кроме служебных: только такие реорганизация трогает.
    bool isOwned(const std::string& table) const {
        return !isServiceTable(table) &&
               std::any_of(target_.modules.begin(), target_.modules.end(),
                           [&table](const ModuleUpdates& module) {
                               return kernel::hasModulePrefix(table, module.module);
                           });
    }

    // Служебные таблицы только дополняются: база должна открываться и старой сборкой.
    void ensureServiceTables() {
        const std::vector<TableDefinition> actual = transaction_.readTables();
        std::vector<TableDefinition> missing;
        for (const TableDefinition& table : reorganizationTables()) {
            const TableDefinition* existing = findByName(actual, table.name);
            if (existing == nullptr) {
                missing.push_back(table);
                continue;
            }
            for (const ColumnDefinition& column : table.columns) {
                if (findByName(existing->columns, column.name) == nullptr) {
                    execute(dialect_.addColumn(table.name, column));
                }
            }
        }
        execute(dialect_.createTables(missing));
        if (findByName(actual, kStepJournalTable) != nullptr) {
            execute(dialect_.dropTables({kStepJournalTable}));
            act(std::string("удалён журнал шагов ") + kStepJournalTable);
        }
    }

    // Все подсказки описания остаются в базе (D-053): по ним старая сборка вернёт прежние имена.
    void recordHints() {
        const auto rows = transaction_.query(std::string("SELECT scope, old_name, new_name FROM ") +
                                             kRenameTable);
        for (const Transaction::Row& row : rows) {
            hints_.push_back({row.at(0).value(), row.at(1).value(), row.at(2).value()});
        }
        for (const RenameHint& hint : target_.renames) {
            if (std::find(hints_.begin(), hints_.end(), hint) != hints_.end()) {
                continue;
            }
            transaction_.execute(std::string("INSERT INTO ") + kRenameTable +
                                 " (scope, old_name, new_name, recorded_at) VALUES (" +
                                 quoteText(hint.scope) + ", " + quoteText(hint.oldName) + ", " +
                                 quoteText(hint.newName) + ", CURRENT_TIMESTAMP)");
            hints_.push_back(hint);
        }
    }

    // name и все имена, связанные с ним подсказками, у которых scope входит в scopes.
    std::set<std::string> sameAs(const std::string& name,
                                 const std::set<std::string>& scopes) const {
        std::set<std::string> names = {name};
        std::vector<std::string> pending = {name};
        while (!pending.empty()) {
            const std::string current = std::move(pending.back());
            pending.pop_back();
            for (const RenameHint& hint : hints_) {
                if (scopes.count(hint.scope) == 0) {
                    continue;
                }
                const std::string* other = hint.oldName == current   ? &hint.newName
                                           : hint.newName == current ? &hint.oldName
                                                                     : nullptr;
                if (other != nullptr && names.insert(*other).second) {
                    pending.push_back(*other);
                }
            }
        }
        return names;
    }

    // Что во что переименовать. wanted - недостающие имена, related(имя) - связанные с ним
    // подсказками, isFree - имя есть в базе, но не в описании. Угадывать нельзя: два кандидата -
    // ошибка.
    template <typename Related, typename IsFree>
    std::map<std::string, std::string> findRenames(const std::vector<std::string>& wanted,
                                                   const std::string& place, Related related,
                                                   IsFree isFree) const {
        std::map<std::string, std::string> renames;
        for (const std::string& name : wanted) {
            std::vector<std::string> candidates;
            for (const std::string& other : related(name)) {
                if (other != name && isFree(other)) {
                    candidates.push_back(other);
                }
            }
            if (candidates.size() > 1) {
                throw StorageError(place + name + ": по прежним именам подходят сразу " +
                                   joined(candidates) + ". Оставьте в базе одно из них");
            }
            if (candidates.empty()) {
                continue;
            }
            const auto [claimed, added] = renames.emplace(candidates.front(), name);
            if (!added) {
                throw StorageError(place + candidates.front() +
                                   " по прежним именам подходит и для " + claimed->second +
                                   ", и для " + name);
            }
        }
        return renames;
    }

    void renameTables() {
        const std::vector<TableDefinition> actual = transaction_.readTables();
        std::vector<std::string> wanted;
        for (const TableDefinition& table : target_.tables) {
            if (findByName(actual, table.name) == nullptr) {
                wanted.push_back(table.name);
            }
        }
        const auto renames = findRenames(
            wanted, "Таблица ", [this](const std::string& name) { return sameAs(name, {""}); },
            [this, &actual](const std::string& name) {
                return findByName(actual, name) != nullptr &&
                       findByName(target_.tables, name) == nullptr && isOwned(name);
            });
        for (const auto& [from, to] : renames) {
            execute(dialect_.renameTable(*findByName(actual, from), to));
            updateJournal("\"table_name\" = " + quoteText(to),
                          "\"table_name\" = " + quoteText(from), "\"record\" = " + quoteText(to),
                          "\"record\" = " + quoteText(from));
            act("таблица " + from + " переименована в " + to);
        }
    }

    void createTables() {
        const std::vector<TableDefinition> actual = transaction_.readTables();
        std::vector<TableDefinition> missing;
        for (const TableDefinition& table : target_.tables) {
            if (findByName(actual, table.name) == nullptr) {
                missing.push_back(table);
            }
        }
        execute(dialect_.createTables(missing));
        for (const TableDefinition& table : missing) {
            act("создана таблица " + table.name);
        }
    }

    void reorganizeColumns(const TableDefinition& table, TableDefinition actual) {
        renameColumns(table, actual);
        for (const ColumnDefinition& column : table.columns) {
            const ColumnDefinition* existing = findByName(actual.columns, column.name);
            if (existing == nullptr) {
                execute(dialect_.addColumn(table.name, column));
                act("добавлена колонка " + table.name + "." + column.name);
            } else if (*existing != column) {
                changeColumn(table.name, *existing, column);
            }
        }
        for (const ColumnDefinition& column : actual.columns) {
            if (findByName(table.columns, column.name) == nullptr) {
                dropColumn(table.name, column.name);
            }
        }
    }

    // Колонки переименовываются по подсказкам любого из имён таблицы.
    void renameColumns(const TableDefinition& table, TableDefinition& actual) {
        std::vector<std::string> wanted;
        for (const ColumnDefinition& column : table.columns) {
            if (findByName(actual.columns, column.name) == nullptr) {
                wanted.push_back(column.name);
            }
        }
        const std::set<std::string> scopes = sameAs(table.name, {""});
        const auto renames = findRenames(
            wanted, "Колонка " + table.name + ".",
            [this, &scopes](const std::string& name) { return sameAs(name, scopes); },
            [&table, &actual](const std::string& name) {
                return findByName(actual.columns, name) != nullptr &&
                       findByName(table.columns, name) == nullptr;
            });
        for (const auto& [from, to] : renames) {
            execute(dialect_.renameColumn(table.name, from, to));
            updateJournal("\"column_name\" = " + quoteText(to),
                          "\"table_name\" = " + quoteText(table.name) +
                              " AND \"column_name\" = " + quoteText(from),
                          {}, {});
            for (ColumnDefinition& column : actual.columns) {
                if (column.name == from) {
                    column.name = to;
                }
            }
            act("колонка " + table.name + "." + from + " переименована в " + to);
        }
    }

    // Значения не должны измениться: смену типа с потерями решает подзадача 2.11 (D-052).
    void changeColumn(const std::string& table, const ColumnDefinition& actual,
                      const ColumnDefinition& expected) {
        const std::string place = "Колонка " + table + "." + actual.name + ": ";
        const std::string change =
            detail::describeColumn(actual) + " → " + detail::describeColumn(expected);
        if (actual.primaryKey != expected.primaryKey || actual.notNull != expected.notNull) {
            throw StorageError(place + "нельзя изменить " + change);
        }
        const bool typeChanged = actual.type != expected.type;
        const bool sameTarget =
            actual.reference.has_value() == expected.reference.has_value() &&
            (!actual.reference || actual.reference->table == expected.reference->table);
        const std::int64_t values = countValues(table, actual.name);
        if (values > 0 && !sameTarget) {
            throw StorageError(place +
                               "ссылки нельзя перевести на другую таблицу, пока в колонке есть " +
                               "значения: " + change);
        }
        if (values > 0 && typeChanged) {
            const auto condition = dialect_.changedValues(actual.name, actual.type, expected.type);
            if (!condition) {
                throw StorageError(place +
                                   "тип нельзя сменить, пока в колонке есть значения: " + change);
            }
            const std::int64_t changed =
                count(table, quoteName(actual.name) + " IS NOT NULL AND (" + *condition + ")");
            if (changed > 0) {
                throw StorageError(place + "при смене типа изменятся значения в " +
                                   std::to_string(changed) + " строках: " + change);
            }
        }
        execute(dialect_.dropReference(table, actual.name));
        execute(dialect_.dropIndex(table, actual.name));
        if (typeChanged) {
            execute(dialect_.changeColumnType(table, actual.name, expected.type, values > 0));
        }
        if (expected.indexed) {
            execute(dialect_.createIndex(table, expected));
        }
        if (expected.reference) {
            execute(dialect_.addReference(table, expected));
        }
        act("изменена колонка " + table + "." + actual.name + ": " + change);
    }

    // До подзадачи 2.11 удаление окончательное, поэтому потери идут в отчёт (D-040).
    void dropColumn(const std::string& table, const std::string& column) {
        const std::int64_t values = countValues(table, column);
        if (values > 0) {
            report_.losses.push_back({table, column, values});
        }
        execute(dialect_.dropColumn(table, column));
        updateJournal("\"column_name\" = " + quoteText(column + deletedMark()),
                      "\"table_name\" = " + quoteText(table) +
                          " AND \"column_name\" = " + quoteText(column),
                      {}, {});
        act("удалена колонка " + table + "." + column);
    }

    void dropTables() {
        std::vector<std::string> extra;
        for (const TableDefinition& table : transaction_.readTables()) {
            if (findByName(target_.tables, table.name) == nullptr && isOwned(table.name)) {
                extra.push_back(table.name);
            }
        }
        for (const std::string& table : extra) {
            const std::int64_t rows = count(table, {});
            if (rows > 0) {
                report_.losses.push_back({table, {}, rows});
            }
        }
        execute(dialect_.dropTables(extra));
        for (const std::string& table : extra) {
            const std::string marked = quoteText(table + deletedMark());
            updateJournal("\"table_name\" = " + marked, "\"table_name\" = " + quoteText(table),
                          "\"record\" = " + marked, "\"record\" = " + quoteText(table));
            act("удалена таблица " + table);
        }
    }

    // Пометка в журнале изменений: новое поле с тем же именем не получит чужую историю.
    std::string deletedMark() {
        if (deletedMark_.empty()) {
            deletedMark_ = " (удалено " + kernel::DateTime::now().toString() + ")";
        }
        return deletedMark_;
    }

    // Журнал изменений (D-045) идёт за таблицами и колонками. В служебной базе журнала нет.
    void updateJournal(const std::string& valueSet, const std::string& valueWhere,
                       const std::string& changeSet, const std::string& changeWhere) {
        if (!hasJournal_) {
            return;
        }
        std::vector<std::string> statements = {std::string("UPDATE ") + kChangeValueTable +
                                               " SET " + valueSet + " WHERE " + valueWhere};
        if (!changeSet.empty()) {
            statements.push_back(std::string("UPDATE ") + kChangeTable + " SET " + changeSet +
                                 " WHERE " + changeWhere);
        }
        execute(statements);
    }

    // Обработчики нужны только при повышении версии. При понижении запоминается меньшая версия,
    // и повторное повышение выполнит их снова.
    void runHandlers() {
        std::map<std::string, int> stored;
        for (const Transaction::Row& row :
             transaction_.query(std::string("SELECT module, version FROM ") + kModuleTable)) {
            stored.emplace(row.at(0).value(), std::stoi(row.at(1).value()));
        }
        for (const ModuleUpdates& module : target_.modules) {
            const auto found = stored.find(module.module);
            const int from = found != stored.end() ? found->second : 0;
            if (module.version > from) {
                runModuleHandlers(module, from);
            }
            if (module.version == from) {
                continue;
            }
            const std::string version = std::to_string(module.version);
            if (found == stored.end()) {
                transaction_.execute(std::string("INSERT INTO ") + kModuleTable +
                                     " (module, version, updated_at) VALUES (" +
                                     quoteText(module.module) + ", " + version +
                                     ", CURRENT_TIMESTAMP)");
                act("версия модуля " + module.module + ": " + version);
            } else {
                transaction_.execute(
                    std::string("UPDATE ") + kModuleTable + " SET version = " + version +
                    ", updated_at = CURRENT_TIMESTAMP WHERE module = " + quoteText(module.module));
                act("версия модуля " + module.module + ": " + std::to_string(from) + " → " +
                    version);
            }
        }
    }

    void runModuleHandlers(const ModuleUpdates& module, int from) {
        std::vector<const UpdateHandler*> handlers;
        for (const UpdateHandler& handler : module.handlers) {
            if (handler.version > from && handler.version <= module.version) {
                handlers.push_back(&handler);
            }
        }
        std::stable_sort(handlers.begin(), handlers.end(),
                         [](const UpdateHandler* left, const UpdateHandler* right) {
                             return left->version < right->version;
                         });
        for (const UpdateHandler* handler : handlers) {
            const std::string title =
                module.module + " " + std::to_string(handler->version) + " " + handler->name;
            try {
                handler->run(transaction_, dialect_);
                transaction_.checkReferences();
            } catch (const std::exception& error) {
                throw StorageError("Обработчик " + title + ": " + error.what());
            }
            act("выполнен обработчик " + title);
        }
    }

    Transaction& transaction_;
    const SqlDialect& dialect_;
    const Target& target_;
    ReorganizationReport report_;
    // Рёбра графа имён: все подсказки, записанные в базу.
    std::vector<RenameHint> hints_;
    bool hasJournal_ = false;
    std::string deletedMark_;
};

} // namespace

UpdateHandler sqlHandler(int version, std::string name, std::vector<EngineSql> variants) {
    return {version, std::move(name),
            [sql = std::move(variants)](Transaction& transaction, const SqlDialect& dialect) {
                const auto found =
                    std::find_if(sql.begin(), sql.end(), [&dialect](const EngineSql& item) {
                        return item.engine == dialect.engine();
                    });
                if (found == sql.end()) {
                    throw StorageError("Нет SQL для этой СУБД");
                }
                transaction.execute(found->sql);
            }};
}

std::vector<RenameHint> renameHints(const kernel::Schema& schema) {
    std::vector<RenameHint> hints;
    for (const auto& record : schema.records()) {
        addHints(hints, {}, record->previousNames, record->name);
        addFieldHints(hints, record->name, record->fields);

        std::vector<std::string> recordNames = record->previousNames;
        recordNames.push_back(record->name);
        for (const kernel::TablePartDescriptor& part : record->tableParts) {
            const std::string table = kernel::tablePartTableName(record->name, part.name);
            // Таблица части меняет имя и вместе со своим Record.
            std::vector<std::string> partNames = part.previousNames;
            partNames.push_back(part.name);
            for (const std::string& recordName : recordNames) {
                for (const std::string& partName : partNames) {
                    const std::string previous = kernel::tablePartTableName(recordName, partName);
                    if (previous != table && previous.size() <= kernel::kMaxNameLength) {
                        hints.push_back({{}, previous, table});
                    }
                }
            }
            addFieldHints(hints, table, part.fields);
        }
    }
    return hints;
}

Target targetOf(const kernel::Schema& schema, std::vector<ModuleUpdates> updates) {
    Target target{describeTables(schema), renameHints(schema)};
    for (const kernel::ModuleDescriptor& module : schema.modules()) {
        const auto found =
            std::find_if(updates.begin(), updates.end(),
                         [&module](const auto& item) { return item.module == module.name; });
        if (found == updates.end()) {
            target.modules.push_back({module.name});
        } else {
            target.modules.push_back(std::move(*found));
            updates.erase(found);
        }
    }
    if (!updates.empty()) {
        throw StorageError("Обновления модуля \"" + updates.front().module +
                           "\", которого нет в схеме или который указан дважды");
    }
    return target;
}

// Новые колонки добавлять без notNull: в строках, записанных старой сборкой, значений нет.
std::vector<TableDefinition> reorganizationTables() {
    const auto required = [](std::string name, ColumnType type) {
        ColumnDefinition column{std::move(name), type};
        column.notNull = true;
        return column;
    };
    const ColumnType identifier{ColumnKind::String, 0, 0, kernel::kMaxNameLength};
    const ColumnType moment{ColumnKind::DateTime};
    ColumnDefinition module = required("module", identifier);
    module.primaryKey = true;
    return {
        {kModuleTable,
         {module, required("version", {ColumnKind::Integer}), required("updated_at", moment)}},
        {kRenameTable,
         {required("scope", identifier), required("old_name", identifier),
          required("new_name", identifier), required("recorded_at", moment)}},
    };
}

ReorganizationReport reorganize(Transaction& transaction, const SqlDialect& dialect,
                                const Target& target) {
    validate(target);
    // Таблицы читаются под блокировкой: иначе два сервера реорганизовали бы базу одновременно.
    transaction.lockDatabase();
    return Reorganizer(transaction, dialect, target).run();
}

} // namespace platform::storage
