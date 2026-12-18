#pragma once

#include "InfobaseManager.hpp"

namespace platform::server {

// Схема, обновления и демо-данные всех модулей, с которыми собран сервер: он обходит их
// циклом (D-055). На этапе 5 их заменят загружаемые модули.
Configuration installedModules();

} // namespace platform::server
