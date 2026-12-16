#pragma once

#include <stdexcept>

namespace platform::storage {

// Любая ошибка работы с БД.
class StorageError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

} // namespace platform::storage
