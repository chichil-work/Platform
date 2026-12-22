#pragma once

#include <stdexcept>

namespace platform::storage {

// Любая ошибка работы с БД.
class StorageError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Запись ссылается на запись, которой нет. Находит фиксация транзакции или checkReferences.
class MissingReference : public StorageError {
public:
    using StorageError::StorageError;
};

} // namespace platform::storage
