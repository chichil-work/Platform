#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Export.hpp>
#include <platform/kernel/FieldValues.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace platform::kernel {

// Строка табличной части. Доступ к полям - как у FieldValues.
class PLATFORM_KERNEL_EXPORT Row {
public:
    const Uuid& id() const noexcept;

    const Value& get(std::string_view name) const;
    void set(std::string_view name, Value value);

    template <FieldCppType T> std::optional<T> get(FieldKey<T> key) const {
        return values_.get(key);
    }
    template <FieldCppType T>
    void set(FieldKey<T> key, std::type_identity_t<std::optional<T>> value) {
        values_.set(key, std::move(value));
    }

private:
    friend class TablePart;
    friend class Record;
    Row(const Uuid& id, FieldValues values);

    Uuid id_;
    FieldValues values_;
};

// Строки табличной части одной записи. Помнит исходный состав и порядок строк.
// Ссылки на Row действительны до следующего добавления, удаления или перемещения строк.
class PLATFORM_KERNEL_EXPORT TablePart {
public:
    const std::string& name() const noexcept;
    std::size_t size() const noexcept;
    const std::vector<Row>& rows() const noexcept;

    // Добавляет в конец, id - новый Uuid v7.
    Row& addRow();
    // KernelError на повтор id или нулевой id.
    Row& addRow(const Uuid& id);
    // nullptr, если строки нет.
    Row* findRow(const Uuid& id) noexcept;
    // KernelError, если строки нет.
    void removeRow(const Uuid& id);
    // KernelError, если строки нет или index >= size().
    void moveRow(const Uuid& id, std::size_t index);

private:
    friend class Record;
    explicit TablePart(std::shared_ptr<const TablePartDescriptor> descriptor);

    void load(const std::vector<RowSnapshot>& rows);
    bool hasOriginalOrder() const noexcept;
    bool isModified() const noexcept;
    // Пусто, если часть не изменена.
    std::optional<TablePartChange> collectChanges() const;
    // При ошибке часть остаётся изменённой наполовину: Record применяет изменения к своей копии.
    void applyChanges(const TablePartChange& change);
    void applyOrder(const std::vector<Uuid>& order);
    void acceptChanges();
    std::size_t requireRow(const Uuid& id) const;
    std::shared_ptr<const FieldSet> fieldSet() const noexcept;

    std::shared_ptr<const TablePartDescriptor> descriptor_;
    std::vector<Row> rows_;
    std::vector<Uuid> originalIds_;
    // Удалённые исходные строки: если вернуть строку с тем же id, нужны её исходные значения.
    std::vector<Row> removedRows_;
};

} // namespace platform::kernel
