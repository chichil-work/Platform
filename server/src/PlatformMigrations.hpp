#pragma once

#include <platform/storage/Migration.hpp>

namespace platform::server {

// Шаги служебного модуля platform: таблица пользователей и встроенные пользователи.
storage::ModuleMigrations platformMigrations();

} // namespace platform::server
