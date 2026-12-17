#pragma once

#include <platform/storage/Migration.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace platform::storage {

// Журнал выполненных шагов. Двойное подчёркивание после имени модуля не даёт ему совпасть с
// таблицей Record.
inline constexpr const char* kMigrationJournalTable = "platform__migration";

// Данные, которые пропадут вместе с колонкой или таблицей. Записи, где была колонка, остаются.
struct DataLoss {
    // "trade/0002 drop_price"
    std::string step;
    std::string table;
    // Пустая строка - удаляется вся таблица.
    std::string column;
    // Сколько заполненных значений в колонке или строк в таблице, всегда больше нуля.
    std::int64_t count = 0;

    friend bool operator==(const DataLoss&, const DataLoss&) = default;
};

struct MigrationReport {
    // Выполненные шаги по порядку: "trade/0002 rename_price".
    std::vector<std::string> applied;
    // Что удаляет ExecuteSql, сюда не попадает.
    std::vector<DataLoss> losses;
};

// Выполняет шаги, которых нет в журнале базы.
// Модули идут в порядке Schema::modules(): зависимости раньше зависящих от них.
//
// Транзакцию фиксирует вызывающий: без commit() база не изменится. Поэтому, если losses не пуст,
// можно сначала предупредить администратора.
//
// StorageError, если шаги составлены неверно, выпущенный шаг изменён, в базе есть неизвестный шаг
// или очередной не выполнился.
MigrationReport applyMigrations(Transaction& transaction, const SqlDialect& dialect,
                                const std::vector<ModuleMigrations>& modules);

// Контрольные суммы в том виде, в каком их хранят базы: "trade/0001" -> "97deb74c3ed59105".
std::map<std::string, std::string> stepChecksums(const std::vector<ModuleMigrations>& modules,
                                                 DatabaseEngine engine);

} // namespace platform::storage
