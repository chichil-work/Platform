#pragma once

#include <platform/storage/Migration.hpp>

#include <vector>

namespace platform::storage::detail {

// Проверяет шаги, не обращаясь к базе. StorageError с именем шага, если он составлен неверно.
void validateMigrations(const std::vector<ModuleMigrations>& modules, DatabaseEngine engine);

// Можно ли сменить тип колонки, не потеряв ни одного значения.
bool keepsAllValues(const ColumnType& from, const ColumnType& to) noexcept;

} // namespace platform::storage::detail
