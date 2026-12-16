#pragma once

#include <platform/kernel/FieldType.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace platform::kernel {

// Имя Record, поля или табличной части: ^[a-z][a-z0-9_]{0,62}$
// 63 байта - предел длины имени в PostgreSQL.
bool isValidName(std::string_view name) noexcept;

struct FieldDescriptor {
    std::string name;
    FieldType type;
    // Проверяется при сохранении записи.
    bool required = false;
    // Модуль-владелец, заполняется при сборке схемы.
    std::string module = {};

    friend bool operator==(const FieldDescriptor&, const FieldDescriptor&) = default;
};

// Упорядоченный набор полей с поиском по имени.
class FieldSet {
public:
    FieldSet() = default;
    explicit FieldSet(std::vector<FieldDescriptor> fields);

    // KernelError, если имя неверное, зарезервировано платформой или уже занято.
    void add(FieldDescriptor field);

    const std::vector<FieldDescriptor>& all() const noexcept;
    std::size_t size() const noexcept;
    std::optional<std::size_t> indexOf(std::string_view name) const noexcept;
    // nullptr, если поля нет.
    const FieldDescriptor* find(std::string_view name) const noexcept;

private:
    std::vector<FieldDescriptor> fields_;
};

// Вложенный список строк, например товары в накладной.
struct TablePartDescriptor {
    std::string name;
    FieldSet fields;
    std::string module = {};
};

// Описание сущности: справочника, документа. Один Record - одна таблица в БД.
struct RecordDescriptor {
    std::string name;
    FieldSet fields;
    std::vector<TablePartDescriptor> tableParts = {};
    std::string module = {};

    // nullptr, если табличной части нет.
    const TablePartDescriptor* findTablePart(std::string_view partName) const noexcept;
};

} // namespace platform::kernel
