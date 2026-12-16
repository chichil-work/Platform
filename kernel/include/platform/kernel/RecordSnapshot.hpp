#pragma once

#include <platform/kernel/Value.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace platform::kernel {

struct FieldValue {
    std::string field;
    Value value = {};

    friend bool operator==(const FieldValue&, const FieldValue&) = default;
};

struct RowSnapshot {
    Uuid id;
    std::vector<FieldValue> fields = {};

    friend bool operator==(const RowSnapshot&, const RowSnapshot&) = default;
};

struct TablePartSnapshot {
    std::string part;
    // В порядке строк.
    std::vector<RowSnapshot> rows = {};

    friend bool operator==(const TablePartSnapshot&, const TablePartSnapshot&) = default;
};

// Кто и когда создал и последним изменил запись. Заполняет сервер.
struct AuditInfo {
    Uuid createdBy;
    DateTime createdAt;
    Uuid updatedBy;
    DateTime updatedAt;

    friend bool operator==(const AuditInfo&, const AuditInfo&) = default;
};

// Полное состояние записи: в таком виде она приходит из хранилища или по сети.
struct RecordSnapshot {
    std::string record;
    Uuid id;
    std::int64_t version = 0;
    bool deleted = false;
    // Пусто у записи, которую ещё не сохраняли.
    std::optional<AuditInfo> audit = {};
    // Пустые поля и пустые табличные части не включаются.
    std::vector<FieldValue> fields = {};
    std::vector<TablePartSnapshot> tableParts = {};

    friend bool operator==(const RecordSnapshot&, const RecordSnapshot&) = default;
};

} // namespace platform::kernel
