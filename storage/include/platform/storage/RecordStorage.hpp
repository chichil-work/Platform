#pragma once

#include <platform/kernel/Record.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/storage/Transaction.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace platform::storage {

// Запись не сохранена: не заполнены обязательные поля.
class ValidationFailed : public StorageError {
public:
    ValidationFailed(const std::string& record, std::vector<kernel::ValidationError> errors);

    const std::vector<kernel::ValidationError>& errors() const noexcept;

private:
    std::vector<kernel::ValidationError> errors_;
};

// Читает и сохраняет записи в пределах одной транзакции. Фиксирует её вызывающий: так можно
// сохранить несколько связанных записей вместе. Права пользователя не проверяет.
// Все аргументы конструктора должны жить дольше этого объекта.
class RecordStorage {
public:
    RecordStorage(Transaction& transaction, const SqlDialect& dialect,
                  const kernel::Schema& schema);

    // Запись со всеми табличными частями, в том числе помеченная на удаление.
    // nullopt, если её нет.
    std::optional<kernel::Record> load(std::string_view record, const kernel::Uuid& id);

    // Применяет изменения к записи в базе и возвращает её новое состояние. Версию, автора и время
    // ставит сама. Если изменений на самом деле нет, версия остаётся прежней.
    //   kernel::VersionConflict - запись уже другой версии, actual() == 0 - её нет в базе;
    //   ValidationFailed - не заполнены обязательные поля. Если меняется только пометка удаления,
    //   поля не проверяются;
    //   kernel::KernelError - изменения не подходят к описанию Record;
    //   StorageError - ошибка СУБД. Ссылки на несуществующие записи находит commit().
    // После любой ошибки транзакцию нужно откатить.
    kernel::Record save(const kernel::ChangeSet& changes, const kernel::Uuid& user);

private:
    using Descriptor = std::shared_ptr<const kernel::RecordDescriptor>;

    std::optional<kernel::RecordSnapshot> readRecord(const kernel::RecordDescriptor& descriptor,
                                                     const kernel::Uuid& id, RowLock lock);
    std::vector<kernel::TablePartSnapshot>
    readTableParts(const kernel::RecordDescriptor& descriptor, const kernel::Uuid& id);
    // 0, если записи нет.
    std::int64_t readVersion(const kernel::RecordDescriptor& descriptor, const kernel::Uuid& id);
    kernel::Record lockRecord(const Descriptor& descriptor, const kernel::Uuid& id);

    void insertRecord(const kernel::ChangeSet& changes, const kernel::SaveStamp& stamp);
    void updateRecord(const kernel::ChangeSet& changes, const kernel::SaveStamp& stamp);
    // previousOrder - id строк до изменений.
    void saveTablePart(const kernel::ChangeSet& changes, const kernel::TablePartChange& part,
                       const std::vector<kernel::Uuid>& previousOrder);

    Transaction& transaction_;
    const SqlDialect& dialect_;
    const kernel::Schema& schema_;
};

} // namespace platform::storage
