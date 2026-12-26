#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Export.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/TablePart.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace platform::kernel {

struct ValidationError {
    // "title" или "lines[2].quantity", строки нумеруются с 1.
    std::string path;
    std::string message;
};

// Запись в памяти: значения полей, строки табличных частей и сведения о том, что изменилось.
class PLATFORM_KERNEL_EXPORT Record {
public:
    // Новая запись, id - Uuid v7.
    static Record create(std::shared_ptr<const RecordDescriptor> descriptor);
    // KernelError на нулевой id.
    static Record create(std::shared_ptr<const RecordDescriptor> descriptor, const Uuid& id);
    // Сохранённая запись. KernelError, если снимок не соответствует описанию.
    static Record fromSnapshot(std::shared_ptr<const RecordDescriptor> descriptor,
                               const RecordSnapshot& snapshot);

    const RecordDescriptor& descriptor() const noexcept;
    const Uuid& id() const noexcept;
    // 0 - ещё не сохранена.
    std::int64_t version() const noexcept;
    bool isNew() const noexcept;
    // Пусто у записи, которую ещё не сохраняли.
    const std::optional<AuditInfo>& audit() const noexcept;

    // Пометка удаления.
    bool isDeleted() const noexcept;
    void setDeleted(bool deleted);

    // Доступ к полям - как у FieldValues.
    const Value& get(std::string_view name) const;
    void set(std::string_view name, Value value);

    template <FieldCppType T> std::optional<T> get(FieldKey<T> key) const {
        return values_.get(key);
    }
    template <FieldCppType T>
    void set(FieldKey<T> key, std::type_identity_t<std::optional<T>> value) {
        values_.set(key, std::move(value));
    }

    // KernelError, если табличной части нет.
    TablePart& tablePart(std::string_view name);
    const TablePart& tablePart(std::string_view name) const;

    // Новая запись изменена всегда.
    bool isModified() const noexcept;
    // Изменена только пометка удаления. При таком сохранении обязательные поля не проверяются:
    // поле могло стать обязательным, когда запись уже была. У новой записи - всегда false.
    bool changesOnlyDeletionMark() const noexcept;
    // Пустые обязательные поля записи и строк.
    std::vector<ValidationError> validate() const;
    // Текущее состояние.
    RecordSnapshot toSnapshot() const;

    // Что отправить на сервер.
    ChangeSet collectChanges() const;
    // Применяет чужие изменения к записи, в которой нет своих. Обязательные поля не проверяет.
    // VersionConflict, если запись уже другой версии. После ошибки запись прежняя.
    // Ссылки на табличные части и строки, полученные раньше, становятся недействительными.
    void applyChanges(const ChangeSet& changes);
    // Делает поля, пометку удаления и строки такими, как в old, например в прежней версии записи.
    // Версия и авторы не меняются: сохранение даст новую версию. KernelError, если old - другая
    // запись или не подходит к описанию. После ошибки запись прежняя.
    void revertTo(const RecordSnapshot& old);
    // После сохранения: текущее состояние становится исходным.
    // KernelError, если версия не больше version() или не указан пользователь.
    void acceptChanges(const SaveStamp& stamp);

private:
    Record(std::shared_ptr<const RecordDescriptor> descriptor, const Uuid& id);

    bool hasOwnChanges() const noexcept;
    bool changesFieldsOrRows() const noexcept;
    std::size_t requireTablePart(std::string_view name) const;

    std::shared_ptr<const RecordDescriptor> descriptor_;
    Uuid id_;
    std::int64_t version_ = 0;
    bool originalDeleted_ = false;
    bool deleted_ = false;
    std::optional<AuditInfo> audit_;
    FieldValues values_;
    // В порядке описания.
    std::vector<TablePart> tableParts_;
};

} // namespace platform::kernel
