#pragma once

#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/storage/AccessRights.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <map>
#include <vector>

namespace platform::storage {

// Часть списка (D-097, D-102). Без права читать Record - пустая, как у пустой таблицы.
// kernel::KernelError - запрос не подходит к описанию Record: нет поля, по нему нельзя сортировать,
// значение не того типа, неверный размер части, поле повторяется или условий слишком много.
// Запросов к базе может быть два, поэтому transaction - от Connection::beginSnapshot().
PLATFORM_STORAGE_EXPORT kernel::ListPage
readList(Transaction& transaction, const SqlDialect& dialect, const kernel::Schema& schema,
         const AccessRights& rights, const kernel::ListQuery& query);

// По чему узнают записи ids одного Record (D-102). Записей, которых нет, нет и в ответе. Пусто,
// если у Record представления нет. Права на чтение записей не нужны (D-138). ids без повторов.
PLATFORM_STORAGE_EXPORT std::map<kernel::Uuid, kernel::Value>
readPresentations(Transaction& transaction, const SqlDialect& dialect,
                  const kernel::RecordDescriptor& record, const std::vector<kernel::Uuid>& ids);

} // namespace platform::storage
