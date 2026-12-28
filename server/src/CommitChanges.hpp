#pragma once

#include "ConnectionPool.hpp"
#include "InfobaseModules.hpp"
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/storage/StorageError.hpp>

#include <stdexcept>
#include <vector>

namespace platform::server {

// Пакет с этим id уже сохранён, но повтор с ним не сходится.
class CommitMismatch : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// У пользователя нет права на одну из записей пакета (D-066, D-080).
class CommitForbidden : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Подключение к СУБД оборвалось, сохранён ли пакет - неизвестно. Повтор с тем же id это выяснит.
class CommitUnknown : public storage::StorageError {
public:
    using storage::StorageError::StorageError;
};

// Сохраняет пакет от имени user (D-046, D-079) и возвращает, что стало с каждой записью, в порядке
// пакета. Права проверяются раньше всего: и до сохранения, и до ответа из журнала. Пакет, который
// уже есть в журнале, не применяется снова: ответ берётся из журнала. Два одинаковых пакета сразу
// идут друг за другом. Пакет, который СУБД отменила из-за взаимной блокировки, повторяется сам.
// Record каждой записи должен быть в схеме configuration, запись не встречается дважды, id пакета
// не нулевой - это проверяет вызывающий. postponed - отложенное user (D-091), которое удаляется
// вместе с сохранением.
//   CommitForbidden;
//   storage::RecordConflict, storage::ValidationFailed, storage::MissingReference;
//   kernel::KernelError - изменения не подходят к описанию Record;
//   kernel::ModuleError - ошибка в коде модуля;
//   CommitMismatch; CommitUnknown; storage::StorageError - ошибка СУБД.
std::vector<protocol::SavedRecord>
commitChanges(ConnectionPool& pool, const Configuration& configuration, const kernel::Uuid& user,
              const kernel::Commit& commit, const std::vector<kernel::Uuid>& postponed);

} // namespace platform::server
