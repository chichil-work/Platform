#pragma once

#include <platform/storage/Export.hpp>

#include <stdexcept>

namespace platform::storage {

// Любая ошибка работы с БД.
class PLATFORM_STORAGE_EXPORT StorageError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Запись ссылается на запись, которой нет. Находит фиксация транзакции или checkReferences.
class PLATFORM_STORAGE_EXPORT MissingReference : public StorageError {
public:
    using StorageError::StorageError;
};

// Транзакция и другая транзакция ждали друг друга, и СУБД отменила эту. Её можно повторить.
class PLATFORM_STORAGE_EXPORT Deadlock : public StorageError {
public:
    using StorageError::StorageError;
};

} // namespace platform::storage
