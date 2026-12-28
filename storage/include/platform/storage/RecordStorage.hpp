#pragma once

#include <platform/kernel/Record.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/SaveEvents.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/StorageError.hpp>
#include <platform/storage/Transaction.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace platform::storage {

class ServerModule;

// Запись не сохранена: не заполнены обязательные поля или отказал модуль.
class PLATFORM_STORAGE_EXPORT ValidationFailed : public StorageError {
public:
    ValidationFailed(const std::string& record, const kernel::Uuid& id,
                     std::vector<kernel::ValidationError> errors);

    const std::string& record() const noexcept;
    const kernel::Uuid& id() const noexcept;
    const std::vector<kernel::ValidationError>& errors() const noexcept;

private:
    std::string record_;
    kernel::Uuid id_;
    std::vector<kernel::ValidationError> errors_;
};

// Запись пакета уже другой версии: VersionConflict с именем Record и id записи.
class PLATFORM_STORAGE_EXPORT RecordConflict : public kernel::VersionConflict {
public:
    RecordConflict(std::string record, const kernel::Uuid& id, std::int64_t expected,
                   std::int64_t actual);

    const std::string& record() const noexcept;
    const kernel::Uuid& id() const noexcept;

private:
    std::string record_;
    kernel::Uuid id_;
};

// Изменённое значение в журнале. Значения - текстом, который не зависит от СУБД.
struct ValueChange {
    // Таблица Record или табличной части.
    std::string table;
    // Только у строк табличной части.
    std::optional<kernel::Uuid> rowId;
    // Поле, deleted или line_number.
    std::string column;
    // nullopt - пусто.
    std::optional<std::string> oldValue;
    std::optional<std::string> newValue;

    friend bool operator==(const ValueChange&, const ValueChange&) = default;
};

// Одно сохранение записи.
struct RecordChange {
    // Версия после сохранения.
    std::int64_t version = 0;
    kernel::Uuid commit;
    kernel::Uuid user;
    kernel::DateTime time;
    // Пусто у создания: значения новой записи в журнал не пишутся.
    std::vector<ValueChange> values = {};
};

// Запись, которую изменил пакет, по журналу.
struct CommittedRecord {
    std::string record;
    kernel::Uuid id;
    kernel::SaveStamp stamp;
};

// Проверять ли записи при сохранении: обязательные поля и проверки модулей.
enum class RecordCheck {
    Run,
    // Для переноса значений администратором (D-057): запись могла не проходить проверку и раньше,
    // перенос одного поля этого не исправит и не должен из-за этого отказывать.
    Skip
};

struct SaveOptions {
    RecordCheck check = RecordCheck::Run;
    // Меняют только тесты.
    std::chrono::milliseconds handlerTimeLimit = kHandlerTimeLimit;
};

// Что стало с записью пакета.
struct StoredRecord {
    // Новое состояние. Запись на самом деле не изменилась - версия прежняя.
    kernel::Record record;
    // Обработчик изменил её: в базе не то, что было в пакете.
    bool changedByModule = false;
};

// Пакет от имени пользователя. Так модуль описывает демо-данные: сервер сохраняет их через save.
struct AuthoredCommit {
    kernel::Uuid user;
    kernel::Commit commit;
};

// Читает и сохраняет записи в пределах одной транзакции. Фиксирует её вызывающий.
// Права пользователя не проверяет. Все аргументы конструктора должны жить дольше этого объекта.
class PLATFORM_STORAGE_EXPORT RecordStorage {
public:
    RecordStorage(Transaction& transaction, const SqlDialect& dialect,
                  const kernel::Schema& schema);

    // Запись со всеми табличными частями, в том числе помеченная на удаление.
    // nullopt, если её нет.
    std::optional<kernel::Record> load(std::string_view record, const kernel::Uuid& id);
    // Версия записи без чтения её полей, 0 - записи нет.
    std::int64_t version(std::string_view record, const kernel::Uuid& id);

    // Применяет изменения пакета к записям в базе и возвращает их в порядке пакета. Версии, автора
    // и время ставит сама, время у всего пакета одно. Каждое сохранение пишет в журнал изменений.
    // modules - серверные части модулей базы, зависимости раньше зависящих: их обработчики
    // получают записи, которые изменились на самом деле (D-119). Порядок: проверка схемой, все
    // beforeSave, снова проверка изменённого ими, запись, все afterSave.
    //   RecordConflict - запись уже другой версии, actual() == 0 - её нет в базе;
    //   ValidationFailed - запись не прошла проверку или отказал обработчик. Если меняется только
    //   пометка удаления, проверки нет, а обработчики работают;
    //   kernel::KernelError - изменения не подходят к описанию Record;
    //   kernel::ModuleError - ошибка в коде модуля или он работал слишком долго;
    //   StorageError - у пакета нет id, запись встречается в нём дважды или ошибка СУБД. Ссылки на
    //   несуществующие записи находит commit().
    // После любой ошибки транзакцию нужно откатить.
    std::vector<StoredRecord> save(const kernel::Commit& commit, const kernel::Uuid& user,
                                   const std::vector<const ServerModule*>& modules,
                                   const SaveOptions& options = {});

    // Сохранения записи из журнала по возрастанию версии. Изменения, сделанные обработчиками
    // обновления готовым SQL, сюда не попадают.
    std::vector<RecordChange> history(std::string_view record, const kernel::Uuid& id);
    // Записи, которые изменил пакет commit. Пусто - пакета не было или он ничего не изменил.
    std::vector<CommittedRecord> committed(const kernel::Uuid& commit);

    // Запись в версии version: текущее состояние, в котором отменены более новые изменения.
    // Поля, которых больше нет, пропускаются, значения разбираются по нынешнему типу поля.
    // nullopt, если записи или версии нет или в журнале не хватает нужных сохранений.
    std::optional<kernel::Record> loadVersion(std::string_view record, const kernel::Uuid& id,
                                              std::int64_t version);

private:
    using Descriptor = std::shared_ptr<const kernel::RecordDescriptor>;
    // Номера строк в базе: id строки -> line_number, по табличным частям.
    using PartLines = std::unordered_map<kernel::Uuid, std::int64_t>;
    using LineNumbers = std::unordered_map<std::string, PartLines>;

    struct Stored {
        kernel::RecordSnapshot snapshot;
        LineNumbers lines;
    };

    // Запись пакета, пока он сохраняется.
    struct Pending {
        // Как она лежит в базе.
        kernel::Record original;
        LineNumbers lines;
        // С изменениями пакета.
        kernel::Record record;
        bool changedByModule = false;
    };
    class PendingReader;
    class SavedFinder;

    // Запись и строки одной версии, без блокировки.
    std::optional<Stored> readConsistent(const kernel::RecordDescriptor& descriptor,
                                         const kernel::Uuid& id);
    std::optional<kernel::RecordSnapshot> readRecord(const kernel::RecordDescriptor& descriptor,
                                                     const kernel::Uuid& id, RowLock lock);
    std::vector<kernel::TablePartSnapshot>
    readTableParts(const kernel::RecordDescriptor& descriptor, const kernel::Uuid& id,
                   LineNumbers& lines);
    // 0, если записи нет.
    std::int64_t readVersion(const kernel::RecordDescriptor& descriptor, const kernel::Uuid& id);
    kernel::Record lockRecord(const Descriptor& descriptor, const kernel::Uuid& id,
                              LineNumbers& lines);
    // Сохранения начиная с версии from.
    std::vector<RecordChange> readChanges(const std::string& record, const kernel::Uuid& id,
                                          std::int64_t from);

    // Блокирует запись и применяет к ней изменения.
    Pending prepare(const kernel::ChangeSet& changes);
    // ValidationFailed, если изменённую запись сохранять нельзя.
    void check(const kernel::Record& record) const;
    // Пишет изменения записи и журнал.
    void write(Pending& item, const kernel::Uuid& commit, const kernel::Uuid& user,
               const kernel::DateTime& time);
    void insertRecord(const kernel::ChangeSet& changes, const kernel::SaveStamp& stamp);
    void updateRecord(const kernel::ChangeSet& changes, const kernel::SaveStamp& stamp);
    // journal - куда записать изменённые значения, nullptr - не записывать.
    void saveTablePart(const kernel::ChangeSet& changes, const kernel::TablePartChange& part,
                       const kernel::TablePart& original, const kernel::FieldSet& fields,
                       const PartLines& previous, std::vector<ValueChange>* journal);
    void writeJournal(const kernel::ChangeSet& changes, const kernel::SaveStamp& stamp,
                      const kernel::Uuid& commit, const std::vector<ValueChange>& values);

    Transaction& transaction_;
    const SqlDialect& dialect_;
    const kernel::Schema& schema_;
};

} // namespace platform::storage
