#pragma once

#include <platform/kernel/Error.hpp>
#include <platform/kernel/Export.hpp>
#include <platform/kernel/RecordSnapshot.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace platform::kernel {

enum class RowChangeKind { Added, Modified, Removed };

struct RowChange {
    RowChangeKind kind = RowChangeKind::Modified;
    Uuid rowId;
    // Для Removed всегда пусто.
    std::vector<FieldValue> fields = {};

    friend bool operator==(const RowChange&, const RowChange&) = default;
};

struct TablePartChange {
    std::string part;
    std::vector<RowChange> rows = {};
    // Полный новый порядок строк. Не задан, если состав и порядок не изменились.
    std::optional<std::vector<Uuid>> order = {};

    friend bool operator==(const TablePartChange&, const TablePartChange&) = default;
};

// Изменения одной записи относительно версии baseVersion: то, что клиент отправляет на сервер.
struct ChangeSet {
    std::string record;
    Uuid id;
    // 0 - создание новой записи.
    std::int64_t baseVersion = 0;
    // Задано, только если пометка удаления изменилась.
    std::optional<bool> deleted = {};
    // Только изменённые. Пустое значение - поле очищено.
    std::vector<FieldValue> fields = {};
    // Только изменённые табличные части.
    std::vector<TablePartChange> tableParts = {};

    friend bool operator==(const ChangeSet&, const ChangeSet&) = default;
};

// Изменения нескольких записей: сохраняются все вместе или ни одна.
struct Commit {
    // Создаёт клиент. По нему сервер узнает повторно присланный пакет.
    Uuid id;
    std::vector<ChangeSet> changes = {};
};

// Отметка сохранения: какую версию, кто и когда записал. Выдаёт сервер.
struct SaveStamp {
    std::int64_t version = 0;
    Uuid user;
    DateTime time;
};

// Запись успел изменить кто-то другой.
class PLATFORM_KERNEL_EXPORT VersionConflict : public KernelError {
public:
    VersionConflict(std::int64_t expected, std::int64_t actual);

    // Версия, от которой сделаны изменения.
    std::int64_t expected() const noexcept;
    // Текущая версия записи.
    std::int64_t actual() const noexcept;

private:
    std::int64_t expected_;
    std::int64_t actual_;
};

} // namespace platform::kernel
