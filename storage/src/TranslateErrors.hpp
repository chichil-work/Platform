#pragma once

#include <platform/storage/StorageError.hpp>

#include <exception>
#include <string>

namespace platform::storage::detail {

// Выполняет действие, превращая исключения libpqxx в StorageError с пояснением.
template <typename Action> auto translateErrors(const std::string& context, Action action) {
    try {
        return action();
    } catch (const std::exception& error) {
        throw StorageError(context + ": " + error.what());
    }
}

} // namespace platform::storage::detail
