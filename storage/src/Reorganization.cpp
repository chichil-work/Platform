#include "FieldTypeText.hpp"
#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/storage/Accounts.hpp>
#include <platform/storage/OpenForms.hpp>
#include <platform/storage/Postponed.hpp>
#include <platform/storage/Reorganization.hpp>
#include <platform/storage/StorageError.hpp>

#include <algorithm>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <variant>

namespace platform::storage {

namespace {

// Колонки служебных таблиц, которые читаются целиком.
const std::vector<std::string> kHintColumns = {"scope", "old_name", "new_name"};
const std::vector<std::string> kDeletedColumns = {"table_name", "column_name", "original_name",
                                                  "reason", "deleted_at"};

// Причины в platform__deleted: поля нет в описании или копия прежних значений до смены типа.
constexpr const char* kRemoved = "removed";
constexpr const char* kTypeChange = "type_change";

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
    for (const std::string& module : target.removedModules) {
        if (!kernel::isValidModuleName(module) || !modules.insert(module).second) {
            throw StorageError("Убираемый модуль \"" + module +
                               "\": неверное или повторное имя, или модуль есть в описании");
        }
    }
}

// Строка platform__deleted.
struct Deleted {
    std::string table;
    // Пусто - удалена таблица.
    std::string column;
    std::string original;
    std::string reason;
    kernel::DateTime deletedAt = {};
};

// Реорганизация одной базы. Таблицы базы перечитываются после каждого этапа.
class Reorganizer {
public:
    Reorganizer(Transaction& transaction, const SqlDialect& dialect, const Target& target)
        : transaction_(transaction), dialect_(dialect), target_(target) {}

    ReorganizationReport run() {
        ensureServiceTables();
        recordHints();
        hasJournal_ = transaction_.tableExists(kChangeValueTable);
        loadDeleted();
        renameTables();
        restoreTables();
        createTables();
        // Изменения колонок одной таблицы не трогают колонки других.
        const std::vector<TableDefinition> actual = transaction_.readTables();
        for (const TableDefinition& table : target_.tables) {
            reorganizeColumns(table, *findByName(actual, table.name));
        }
        removeTables();
        runHandlers();
        forgetModules();

        std::vector<std::string> modules;
        for (const ModuleUpdates& module : target_.modules) {
            modules.push_back(module.module);
        }
        for (const std::string& module : target_.removedModules) {
            modules.push_back(module);
        }
        report_.differences =
            compareTables(target_.tables, modules, withoutDeleted(transaction_.readTables()));
        return std::move(report_);
    }

    std::vector<DeletedObject> listDeleted() {
        loadDeleted();
        return describeDeleted();
    }

    // Колонки удалённых таблиц уходят вместе с таблицами.
    std::vector<DeletedObject> purge() {
        hasJournal_ = transaction_.tableExists(kChangeValueTable);
        loadDeleted();
        std::vector<DeletedObject> purged = describeDeleted();
        std::vector<std::string> tables;
        for (const Deleted& item : deleted_) {
            if (item.column.empty()) {
                tables.push_back(item.table);
            } else if (!isDeletedTable(item.table)) {
                execute(dialect_.dropColumn(item.table, item.column));
                renameInJournal(item.table, item.column, item.original + deletedMark());
            }
        }
        execute(dialect_.dropTables(tables));
        for (const Deleted& item : deleted_) {
            if (item.column.empty()) {
                moveInJournal(item.table, item.original + deletedMark());
            }
        }
        if (!deleted_.empty()) {
            transaction_.execute(dialect_.deleteByKeys(kDeletedTable, {}));
        }
        deleted_.clear();
        return purged;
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
        const auto rows = transaction_.query(dialect_.countRows(table, condition));
        return std::stoll(rows.at(0).at(0).value());
    }

    std::int64_t countValues(const std::string& table, const std::string& column) {
        return count(table, dialect_.filled(column));
    }

    // Время записи в служебную таблицу: одно на всю реорганизацию.
    std::optional<std::string> now() const { return dialect_.toText(startedAt_); }

    // Таблица модулей target, в том числе убираемых, кроме служебных: только такие реорганизация
    // трогает.
    bool isOwned(const std::string& table) const {
        return !isServiceTable(table) &&
               (std::any_of(target_.modules.begin(), target_.modules.end(),
                            [&table](const ModuleUpdates& module) {
                                return kernel::hasModulePrefix(table, module.module);
                            }) ||
                std::any_of(target_.removedModules.begin(), target_.removedModules.end(),
                            [&table](const std::string& module) {
                                return kernel::hasModulePrefix(table, module);
                            }));
    }

    // Служебные таблицы только дополняются: база должна открываться и старой сборкой.
    void ensureServiceTables() {
        const std::vector<TableDefinition> actual = transaction_.readTables();
        // В новой базе служебные таблицы создаются молча.
        const bool reorganized = findByName(actual, kModuleTable) != nullptr;
        std::vector<TableDefinition> missing;
        for (const TableDefinition& table : reorganizationTables()) {
            const TableDefinition* existing = findByName(actual, table.name);
            if (existing == nullptr) {
                missing.push_back(table);
                if (reorganized) {
                    act("создана служебная таблица " + table.name);
                }
                continue;
            }
            for (const ColumnDefinition& column : table.columns) {
                if (findByName(existing->columns, column.name) == nullptr) {
                    execute(dialect_.addColumn(table.name, column));
                    act("добавлена колонка " + table.name + "." + column.name);
                }
            }
        }
        execute(dialect_.createTables(missing));
    }

    // Все подсказки описания остаются в базе (D-053): по ним старая сборка вернёт прежние имена.
    void recordHints() {
        const auto rows = transaction_.query(dialect_.selectRows(kRenameTable, kHintColumns, {}));
        for (const Transaction::Row& row : rows) {
            hints_.push_back({row.at(0).value(), row.at(1).value(), row.at(2).value()});
        }
        for (const RenameHint& hint : target_.renames) {
            if (std::find(hints_.begin(), hints_.end(), hint) != hints_.end()) {
                continue;
            }
            transaction_.query(
                dialect_.insertRow(kRenameTable, {"scope", "old_name", "new_name", "recorded_at"}),
                {hint.scope, hint.oldName, hint.newName, now()});
            hints_.push_back(hint);
        }
    }

    // Строки без колонки или таблицы (их могла удалить сборка 2.10) забываются.
    void loadDeleted() {
        if (!transaction_.tableExists(kDeletedTable)) {
            return;
        }
        const std::vector<TableDefinition> actual = transaction_.readTables();
        const auto rows = transaction_.query(dialect_.selectRows(
            kDeletedTable, kDeletedColumns, {"deleted_at", "table_name", "column_name"}));
        for (const Transaction::Row& row : rows) {
            Deleted item{row.at(0).value(), row.at(1).value(), row.at(2).value(),
                         row.at(3).value()};
            item.deletedAt =
                std::get<kernel::DateTime>(dialect_.fromText(row.at(4), ColumnKind::DateTime));
            const TableDefinition* table = findByName(actual, item.table);
            if (table != nullptr &&
                (item.column.empty() || findByName(table->columns, item.column) != nullptr)) {
                deleted_.push_back(std::move(item));
            } else {
                forget(item);
            }
        }
    }

    std::vector<DeletedObject> describeDeleted() {
        std::vector<DeletedObject> objects;
        for (const Deleted& item : deleted_) {
            const std::int64_t amount =
                item.column.empty() ? count(item.table, {}) : countValues(item.table, item.column);
            const DeletionReason reason =
                item.reason == kTypeChange ? DeletionReason::TypeChange : DeletionReason::Removed;
            objects.push_back(
                {item.table, item.column, item.original, reason, item.deletedAt, amount});
        }
        return objects;
    }

    bool isDeletedTable(const std::string& table) const {
        return std::any_of(deleted_.begin(), deleted_.end(), [&table](const Deleted& item) {
            return item.column.empty() && item.table == table;
        });
    }

    bool isDeletedColumn(const std::string& table, const std::string& column) const {
        return std::any_of(deleted_.begin(), deleted_.end(), [&](const Deleted& item) {
            return !item.column.empty() && item.table == table && item.column == column;
        });
    }

    // Последняя по времени удалённая таблица (table пустое) или колонка таблицы table, чьё
    // прежнее имя среди names. Копии до смены типа сами не возвращаются.
    std::optional<Deleted> lastRemoved(const std::string& table,
                                       const std::set<std::string>& names) const {
        for (auto item = deleted_.rbegin(); item != deleted_.rend(); ++item) {
            const bool place = table.empty() ? item->column.empty()
                                             : !item->column.empty() && item->table == table;
            if (place && item->reason == kRemoved && names.count(item->original) > 0) {
                return *item;
            }
        }
        return std::nullopt;
    }

    void remember(Deleted item) {
        item.deletedAt = startedAt_;
        transaction_.query(
            dialect_.insertRow(kDeletedTable, kDeletedColumns),
            {item.table, item.column, item.original, item.reason, dialect_.toText(item.deletedAt)});
        deleted_.push_back(std::move(item));
    }

    void forget(const Deleted& item) {
        transaction_.query(dialect_.deleteByKeys(kDeletedTable, {"table_name", "column_name"}),
                           {item.table, item.column});
        std::erase_if(deleted_, [&item](const Deleted& other) {
            return other.table == item.table && other.column == item.column;
        });
    }

    // Таблица сменила имя: за ней идут журнал изменений и удалённые колонки в ней.
    void moveTable(const std::string& from, const std::string& to) {
        moveInJournal(from, to);
        bool moved = false;
        for (Deleted& item : deleted_) {
            if (item.table == from) {
                item.table = to;
                moved = true;
            }
        }
        if (moved) {
            transaction_.query(dialect_.updateByKeys(kDeletedTable, {"table_name"}, {"table_name"}),
                               {to, from});
        }
    }

    // Без удалённых таблиц и колонок: их сверка лишними не считает.
    std::vector<TableDefinition> withoutDeleted(std::vector<TableDefinition> tables) const {
        std::erase_if(tables,
                      [this](const TableDefinition& table) { return isDeletedTable(table.name); });
        for (TableDefinition& table : tables) {
            std::erase_if(table.columns, [this, &table](const ColumnDefinition& column) {
                return isDeletedColumn(table.name, column.name);
            });
        }
        return tables;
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
                       findByName(target_.tables, name) == nullptr && isOwned(name) &&
                       !isDeletedTable(name);
            });
        for (const auto& [from, to] : renames) {
            execute(dialect_.renameTable(*findByName(actual, from), to));
            moveTable(from, to);
            act("таблица " + from + " переименована в " + to);
        }
    }

    // Таблица, которой нет в базе, возвращается из удалённых с данными (D-050).
    void restoreTables() {
        const std::vector<TableDefinition> actual = transaction_.readTables();
        for (const TableDefinition& table : target_.tables) {
            if (findByName(actual, table.name) != nullptr) {
                continue;
            }
            const std::optional<Deleted> item = lastRemoved({}, sameAs(table.name, {""}));
            if (!item) {
                continue;
            }
            execute(dialect_.renameTable(*findByName(actual, item->table), table.name));
            forget(*item);
            moveTable(item->table, table.name);
            act("возвращена таблица " + table.name + " из " + item->table);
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
        restoreColumns(table, actual);
        for (const ColumnDefinition& column : table.columns) {
            const ColumnDefinition* existing = findByName(actual.columns, column.name);
            if (existing == nullptr) {
                execute(dialect_.addColumn(table.name, column));
                act("добавлена колонка " + table.name + "." + column.name);
            } else if (*existing != column) {
                // Копия: changeColumn добавляет колонки в actual.
                const ColumnDefinition current = *existing;
                changeColumn(table.name, actual, current, column);
            }
        }
        const std::vector<ColumnDefinition> columns = actual.columns;
        for (const ColumnDefinition& column : columns) {
            if (findByName(table.columns, column.name) == nullptr &&
                !isDeletedColumn(table.name, column.name)) {
                removeColumn(table.name, actual, column);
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
            [this, &table, &actual](const std::string& name) {
                return findByName(actual.columns, name) != nullptr &&
                       findByName(table.columns, name) == nullptr &&
                       !isDeletedColumn(table.name, name);
            });
        for (const auto& [from, to] : renames) {
            execute(dialect_.renameColumn(table.name, from, to));
            renameInJournal(table.name, from, to);
            renameIn(actual, from, to);
            act("колонка " + table.name + "." + from + " переименована в " + to);
        }
    }

    // Колонка, которой нет в таблице, возвращается из удалённых с данными (D-050). Ссылку и
    // индекс ей вернёт changeColumn.
    void restoreColumns(const TableDefinition& table, TableDefinition& actual) {
        const std::set<std::string> scopes = sameAs(table.name, {""});
        for (const ColumnDefinition& column : table.columns) {
            if (findByName(actual.columns, column.name) != nullptr) {
                continue;
            }
            const std::optional<Deleted> item =
                lastRemoved(table.name, sameAs(column.name, scopes));
            if (!item) {
                continue;
            }
            execute(dialect_.renameColumn(table.name, item->column, column.name));
            forget(*item);
            renameInJournal(table.name, item->column, column.name);
            renameIn(actual, item->column, column.name);
            act("возвращена колонка " + table.name + "." + column.name + " из " + item->column);
        }
    }

    static void renameIn(TableDefinition& table, const std::string& from, const std::string& to) {
        for (ColumnDefinition& column : table.columns) {
            if (column.name == from) {
                column.name = to;
            }
        }
    }

    // Значения, которые изменятся, сначала копируются в удалённую колонку (D-052). Ссылке, которая
    // добавляется заново или ведёт в другую таблицу, не подходят значения без строки в её таблице.
    void changeColumn(const std::string& table, TableDefinition& actualTable,
                      const ColumnDefinition& actual, const ColumnDefinition& expected) {
        const std::string place = "Колонка " + table + "." + actual.name + ": ";
        std::string change =
            detail::describeColumn(actual) + " → " + detail::describeColumn(expected);
        if (actual.primaryKey != expected.primaryKey || actual.notNull != expected.notNull) {
            throw StorageError(place + "нельзя изменить " + change);
        }
        const bool typeChanged = actual.type != expected.type;
        const std::optional<ColumnReference>& reference = expected.reference;
        const bool linking =
            reference && (!actual.reference || actual.reference->table != reference->table);
        std::optional<Conversion> conversion;
        if (typeChanged && !linking) {
            conversion = dialect_.conversion(actual.name, actual.type, expected.type);
        }
        std::string dangling;
        if (reference && linking) {
            dangling = dialect_.dangling(actual.name, reference->table);
        }

        std::int64_t changed = 0;
        if (typeChanged && conversion) {
            changed = count(table, dialect_.changedBy(actual.name, *conversion));
        } else if (typeChanged) {
            changed = countValues(table, actual.name);
        } else if (linking) {
            changed = count(table, dangling);
        }
        // Строки табличной части без записи-владельца удалило бы каскадное удаление.
        const bool deletesRows =
            reference && linking && !typeChanged && changed > 0 && reference->cascade;
        if (changed > 0 && !deletesRows && expected.notNull) {
            throw StorageError(
                place + "в " + std::to_string(changed) +
                " строках значение стало бы пустым, а колонка обязательная: " + change);
        }
        if (changed > 0 && !deletesRows) {
            const std::string kept = keepCopy(table, actualTable, actual);
            report_.losses.push_back({table, actual.name, changed, kept});
            change += ", прежние значения в " + table + "." + kept;
        }
        if (deletesRows) {
            report_.losses.push_back({table, actual.name, changed, {}});
            change += ", удалено строк без записи-владельца: " + std::to_string(changed);
        }

        execute(dialect_.dropReference(table, actual.name));
        execute(dialect_.dropIndex(table, actual.name));
        if (deletesRows) {
            execute({dialect_.deleteRows(table, dangling)});
        } else if (!typeChanged && changed > 0) {
            execute({dialect_.clearColumn(table, actual.name, dangling)});
        }
        if (typeChanged) {
            execute(dialect_.changeColumnType(
                table, actual.name, expected.type,
                conversion ? std::optional<std::string>(conversion->value) : std::nullopt));
        }
        execute(dialect_.createIndex(table, expected));
        if (expected.reference) {
            execute(dialect_.addReference(table, expected));
        }
        act("изменена колонка " + table + "." + actual.name + ": " + change);
    }

    // Копия значений до смены типа: удалённая колонка с прежним типом.
    std::string keepCopy(const std::string& table, TableDefinition& actualTable,
                         const ColumnDefinition& column) {
        const ColumnDefinition copy{deletedName(column.name,
                                                [&actualTable](const std::string& name) {
                                                    return findByName(actualTable.columns, name) !=
                                                           nullptr;
                                                }),
                                    column.type};
        execute(dialect_.addColumn(table, copy));
        execute({dialect_.copyColumn(table, column.name, copy.name)});
        actualTable.columns.push_back(copy);
        remember({table, copy.name, column.name, kTypeChange});
        return copy.name;
    }

    // Колонка с данными только переименовывается (D-050), пустая удаляется сразу.
    void removeColumn(const std::string& table, TableDefinition& actualTable,
                      const ColumnDefinition& column) {
        if (countValues(table, column.name) == 0) {
            execute(dialect_.dropColumn(table, column.name));
            renameInJournal(table, column.name, column.name + deletedMark());
            act("удалена пустая колонка " + table + "." + column.name);
            return;
        }
        const std::string name = deletedName(column.name, [&actualTable](const std::string& item) {
            return findByName(actualTable.columns, item) != nullptr;
        });
        execute(dialect_.dropReference(table, column.name));
        execute(dialect_.dropIndex(table, column.name));
        if (column.notNull) {
            execute(dialect_.dropNotNull(table, column.name));
        }
        execute(dialect_.renameColumn(table, column.name, name));
        renameInJournal(table, column.name, name);
        renameIn(actualTable, column.name, name);
        remember({table, name, column.name, kRemoved});
        act("удалена колонка " + table + "." + column.name + ", данные в " + name);
    }

    // Таблицы с данными только переименовываются (D-050), пустые удаляются сразу.
    void removeTables() {
        const std::vector<TableDefinition> actual = transaction_.readTables();
        std::vector<std::string> empty;
        for (const TableDefinition& table : actual) {
            if (findByName(target_.tables, table.name) != nullptr || !isOwned(table.name) ||
                isDeletedTable(table.name)) {
                continue;
            }
            if (count(table.name, {}) == 0) {
                empty.push_back(table.name);
            } else {
                softDeleteTable(table, actual);
            }
        }
        execute(dialect_.dropTables(empty));
        for (const std::string& table : empty) {
            moveInJournal(table, table + deletedMark());
            const std::vector<Deleted> inside = deleted_;
            for (const Deleted& item : inside) {
                if (item.table == table) {
                    forget(item);
                }
            }
            act("удалена пустая таблица " + table);
        }
    }

    // Ссылки и индексы снимаются, NOT NULL и первичный ключ остаются.
    void softDeleteTable(const TableDefinition& table, const std::vector<TableDefinition>& actual) {
        TableDefinition stripped = table;
        for (ColumnDefinition& column : stripped.columns) {
            if (column.reference) {
                execute(dialect_.dropReference(table.name, column.name));
            }
            if (column.indexed || column.sorted) {
                execute(dialect_.dropIndex(table.name, column.name));
            }
            column.reference.reset();
            column.indexed = false;
            column.sorted = false;
        }
        const std::string name = deletedName(table.name, [this, &actual](const std::string& item) {
            return findByName(actual, item) != nullptr ||
                   findByName(target_.tables, item) != nullptr || isDeletedTable(item);
        });
        execute(dialect_.renameTable(stripped, name));
        moveTable(table.name, name);
        remember({name, {}, table.name, kRemoved});
        act("удалена таблица " + table.name + ", данные в " + name);
    }

    // Пометка в журнале изменений: новое поле с тем же именем не получит чужую историю.
    std::string deletedMark() {
        if (deletedMark_.empty()) {
            deletedMark_ = " (удалено " + startedAt_.toString() + ")";
        }
        return deletedMark_;
    }

    // Журнал изменений (D-045) идёт за таблицами и колонками. В служебной базе журнала нет.
    void updateJournal(const std::string& table, const std::vector<std::string>& columns,
                       const std::vector<std::string>& keys, const Transaction::Row& values) {
        if (!hasJournal_) {
            return;
        }
        transaction_.query(dialect_.updateByKeys(table, columns, keys), values);
        transaction_.checkReferences();
    }

    void moveInJournal(const std::string& from, const std::string& to) {
        updateJournal(kChangeValueTable, {"table_name"}, {"table_name"}, {to, from});
        updateJournal(kChangeTable, {"record"}, {"record"}, {to, from});
    }

    void renameInJournal(const std::string& table, const std::string& from, const std::string& to) {
        updateJournal(kChangeValueTable, {"column_name"}, {"table_name", "column_name"},
                      {to, table, from});
    }

    // Обработчики нужны только при повышении версии. При понижении запоминается меньшая версия,
    // и повторное повышение выполнит их снова.
    void runHandlers() {
        std::map<std::string, int> stored;
        for (const Transaction::Row& row :
             transaction_.query(dialect_.selectRows(kModuleTable, {"module", "version"}, {}))) {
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
                transaction_.query(
                    dialect_.insertRow(kModuleTable, {"module", "version", "updated_at"}),
                    {module.module, version, now()});
                act("версия модуля " + module.module + ": " + version);
            } else {
                transaction_.query(
                    dialect_.updateByKeys(kModuleTable, {"version", "updated_at"}, {"module"}),
                    {version, now(), module.module});
                act("версия модуля " + module.module + ": " + std::to_string(from) + " → " +
                    version);
            }
        }
    }

    // Без строки в platform__module база снова открывается без убранного модуля (D-089).
    void forgetModules() {
        std::set<std::string> stored;
        for (const Transaction::Row& row :
             transaction_.query(dialect_.selectRows(kModuleTable, {"module"}, {}))) {
            stored.insert(row.at(0).value());
        }
        for (const std::string& module : target_.removedModules) {
            if (stored.count(module) > 0) {
                transaction_.query(dialect_.deleteByKeys(kModuleTable, {"module"}), {module});
                act("модуль " + module + " убран из базы");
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
    // Удалённое по platform__deleted, по возрастанию времени.
    std::vector<Deleted> deleted_;
    bool hasJournal_ = false;
    std::string deletedMark_;
    // Время всех записей в служебные таблицы, как прежде CURRENT_TIMESTAMP транзакции.
    const kernel::DateTime startedAt_ = kernel::DateTime::now();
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

std::vector<std::string> missingModules(Transaction& transaction, const SqlDialect& dialect,
                                        const Target& target) {
    if (!transaction.tableExists(kModuleTable)) {
        return {};
    }
    std::set<std::string> known(target.removedModules.begin(), target.removedModules.end());
    for (const ModuleUpdates& module : target.modules) {
        known.insert(module.module);
    }
    std::vector<std::string> missing;
    for (const Transaction::Row& row :
         transaction.query(dialect.selectRows(kModuleTable, {"module"}, {"module"}))) {
        std::string module = row.at(0).value();
        if (known.count(module) == 0) {
            missing.push_back(std::move(module));
        }
    }
    return missing;
}

// Новые колонки добавлять без notNull: в строках, записанных старой сборкой, значений нет.
std::vector<TableDefinition> reorganizationTables() {
    const auto required = [](std::string name, ColumnType type) {
        ColumnDefinition column{std::move(name), type};
        column.notNull = true;
        return column;
    };
    constexpr std::size_t kReasonLength = 20;
    const ColumnType identifier{ColumnKind::String, 0, 0, kernel::kMaxNameLength};
    const ColumnType moment{ColumnKind::DateTime};
    ColumnDefinition module = required("module", identifier);
    module.primaryKey = true;
    // Хеш с параметрами и солью текстом, см. server/src/Password.hpp.
    constexpr std::size_t kHashLength = 200;
    // 32 байта в шестнадцатеричном виде, см. server/src/Login.cpp.
    constexpr std::size_t kDraftKeyLength = 64;
    ColumnDefinition userId = required("user_id", {ColumnKind::Uuid});
    userId.primaryKey = true;
    constexpr std::size_t kFormKindLength = 20;
    ColumnDefinition rowId = required("id", {ColumnKind::Uuid});
    rowId.primaryKey = true;
    return {
        {kModuleTable,
         {module, required("version", {ColumnKind::Integer}), required("updated_at", moment)}},
        {kRenameTable,
         {required("scope", identifier), required("old_name", identifier),
          required("new_name", identifier), required("recorded_at", moment)}},
        {kDeletedTable,
         {required("table_name", identifier), required("column_name", identifier),
          required("original_name", identifier),
          required("reason", {ColumnKind::String, 0, 0, kReasonLength}),
          required("deleted_at", moment)}},
        // Без внешнего ключа: служебные таблицы создаются раньше platform_user.
        {kPasswordTable,
         {userId, required("hash", {ColumnKind::String, 0, 0, kHashLength}),
          required("updated_at", moment)}},
        {kDraftKeyTable,
         {userId, required("key", {ColumnKind::String, 0, 0, kDraftKeyLength}),
          required("created_at", moment)}},
        {kOpenFormTable,
         {rowId,
          required("user_id", {ColumnKind::Uuid}),
          required("kind", {ColumnKind::String, 0, 0, kFormKindLength}),
          required("record", identifier),
          {"record_id", {ColumnKind::Uuid}}}},
        // Содержимое - сообщение Draft в base64, см. server/src/Postponed.cpp.
        {kPostponedTable,
         {rowId, required("user_id", {ColumnKind::Uuid}), required("record", identifier),
          required("record_id", {ColumnKind::Uuid}), required("postponed_at", moment),
          required("content", {ColumnKind::Text})}},
    };
}

ReorganizationReport reorganize(Transaction& transaction, const SqlDialect& dialect,
                                const Target& target) {
    validate(target);
    // Таблицы читаются под блокировкой: иначе два сервера реорганизовали бы базу одновременно.
    transaction.lockDatabase();
    return Reorganizer(transaction, dialect, target).run();
}

std::string deletedName(const std::string& name,
                        const std::function<bool(const std::string&)>& isTaken) {
    for (int number = 1;; ++number) {
        const std::string suffix =
            number == 1 ? std::string("__deleted") : "__deleted_" + std::to_string(number);
        const std::string candidate =
            name.substr(0, std::min(name.size(), kernel::kMaxNameLength - suffix.size())) + suffix;
        if (!isTaken(candidate)) {
            return candidate;
        }
    }
}

std::vector<DeletedObject> deletedObjects(Transaction& transaction, const SqlDialect& dialect) {
    const Target none{};
    return Reorganizer(transaction, dialect, none).listDeleted();
}

std::vector<DeletedObject> purgeDeleted(Transaction& transaction, const SqlDialect& dialect) {
    transaction.lockDatabase();
    const Target none{};
    return Reorganizer(transaction, dialect, none).purge();
}

} // namespace platform::storage
