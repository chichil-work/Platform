#pragma once

#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/Reorganization.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace platform::storage {

class ServerModule;

// Поле, в которое можно перенести значения удалённой колонки (D-052, D-057).
struct FieldCandidate {
    std::string field;
    // Заполненных значений в поле.
    std::int64_t filled = 0;

    friend bool operator==(const FieldCandidate&, const FieldCandidate&) = default;
};

struct DeletedColumn {
    DeletedObject column;
    // Лучшие сначала, не больше трёх. Пусто - подходящих полей нет.
    std::vector<FieldCandidate> fields = {};
};

// Удалённые колонки таблиц Record и табличных частей schema с полями для переноса: поля той же
// таблицы, в тип которых переводятся значения. Первым - поле, копией которого до смены типа
// служит колонка, затем пустые поля, затем похожие по имени. Колонок удалённых таблиц нет.
// По возрастанию времени удаления.
PLATFORM_STORAGE_EXPORT std::vector<DeletedColumn>
deletedColumns(Transaction& transaction, const SqlDialect& dialect, const kernel::Schema& schema);

// Перенос значений удалённой колонки column таблицы table в поле field той же таблицы.
struct ColumnMove {
    std::string table;
    std::string column;
    std::string field;
    // Перезаписать заполненные поля, где значение другое. Прежнее значение остаётся в журнале.
    bool overwrite = false;
};

// Куда попадут непустые значения колонки.
struct MoveCounts {
    // Перенесутся без изменений.
    std::int64_t asIs = 0;
    // Перенесутся, но изменятся при переводе типа (D-052).
    std::int64_t changed = 0;
    // Из asIs и changed: перезапишут заполненное поле. Только с overwrite.
    std::int64_t overwritten = 0;
    // Не переводятся в тип поля или ссылаются на запись, которой нет: не переносятся.
    std::int64_t notConverted = 0;
    // Поле уже заполнено, без overwrite, или в нём то же значение: не трогается.
    std::int64_t filled = 0;
    // Записей, которые изменил перенос. Только у moveColumn.
    std::int64_t records = 0;

    friend bool operator==(const MoveCounts&, const MoveCounts&) = default;
};

// Что сделает moveColumn. База не меняется. StorageError, если table - не таблица Record или
// табличной части schema, column - не удалённая колонка этой таблицы, field - не её поле или
// значения колонки в тип поля не переводятся.
PLATFORM_STORAGE_EXPORT MoveCounts planMove(Transaction& transaction, const SqlDialect& dialect,
                                            const kernel::Schema& schema, const ColumnMove& move);

// Переносит значения в пустые поля, с overwrite - и в заполненные, обычным сохранением одним
// пакетом от имени user: растут версии, пишется журнал, работают обработчики modules. Сами записи
// не проверяются (D-057).
// Удалённая колонка остаётся, повторный перенос ничего не меняет. Транзакцию фиксирует
// вызывающий. Ошибки - как у planMove и RecordStorage::save.
PLATFORM_STORAGE_EXPORT MoveCounts moveColumn(Transaction& transaction, const SqlDialect& dialect,
                                              const kernel::Schema& schema, const ColumnMove& move,
                                              const kernel::Uuid& user,
                                              const std::vector<const ServerModule*>& modules);

} // namespace platform::storage
