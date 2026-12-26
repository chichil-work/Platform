#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/FieldKey.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/RecordSnapshot.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace platform::kernel {

// Значения одного набора полей: исходные и текущие. Общая часть записи и строки табличной части.
// Неизвестное поле, неподходящее значение или ключ не того типа - KernelError.
class PLATFORM_KERNEL_EXPORT FieldValues {
public:
    // Все поля пустые.
    explicit FieldValues(std::shared_ptr<const FieldSet> fields);
    // Загруженные значения считаются исходными. Повтор поля - KernelError.
    FieldValues(std::shared_ptr<const FieldSet> fields, const std::vector<FieldValue>& values);

    const Value& get(std::string_view name) const;
    void set(std::string_view name, Value value);

    template <FieldCppType T> std::optional<T> get(FieldKey<T> key) const {
        const Value& value = current_[requireKey(key)];
        if (const T* typed = std::get_if<T>(&value)) {
            return *typed;
        }
        return std::nullopt;
    }

    // std::nullopt очищает поле.
    template <FieldCppType T>
    void set(FieldKey<T> key, std::type_identity_t<std::optional<T>> value) {
        const std::size_t index = requireKey(key);
        setAt(index, value ? Value(std::in_place_type<T>, *std::move(value)) : Value{});
    }

    // Очищает все поля, исходные значения остаются.
    void clear() noexcept;
    // Записывает несколько значений. Повтор поля - KernelError, часть значений может примениться.
    void assign(const std::vector<FieldValue>& values);
    // Текущие значения становятся исходными.
    void acceptChanges();

    bool isModified() const noexcept;
    // В порядке полей. Очищенное поле входит с пустым значением.
    std::vector<FieldValue> changedFields() const;
    // Непустые поля в порядке полей.
    std::vector<FieldValue> filledFields() const;
    // Имена пустых обязательных полей.
    std::vector<std::string> missingFields() const;

private:
    std::size_t requireIndex(std::string_view name) const;
    void setAt(std::size_t index, Value value);
    [[noreturn]] static void failKeyType(std::string_view name);

    template <FieldCppType T> std::size_t requireKey(FieldKey<T> key) const {
        const std::size_t index = requireIndex(key.name);
        if (!storesType<T>(fields_->all()[index].type.kind())) {
            failKeyType(key.name);
        }
        return index;
    }

    std::shared_ptr<const FieldSet> fields_;
    // Индексы совпадают с порядком полей в описании.
    std::vector<Value> original_;
    std::vector<Value> current_;
};

} // namespace platform::kernel
