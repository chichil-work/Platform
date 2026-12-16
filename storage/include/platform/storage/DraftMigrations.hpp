#pragma once

#include <platform/kernel/Schema.hpp>
#include <platform/storage/CompareTables.hpp>
#include <platform/storage/Migration.hpp>

#include <string>
#include <vector>

namespace platform::storage {

// Заготовки новых шагов на C++, по одному на модуль. Пустая строка, если различий нет.
// Разработчик проверяет заготовку и добавляет её в шаги модуля: отличить переименование колонки от
// удаления и добавления, а также решить судьбу данных может только он.
std::string draftMigrations(const std::vector<TableDifference>& differences,
                            const kernel::Schema& schema,
                            const std::vector<ModuleMigrations>& migrations);

} // namespace platform::storage
