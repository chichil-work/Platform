#pragma once

#include <platform/storage/Reorganization.hpp>

namespace platform::server {

// Обновления служебного модуля platform: встроенные пользователи, их логины, роль администратора
// информационной базы.
storage::ModuleUpdates platformUpdates();

} // namespace platform::server
