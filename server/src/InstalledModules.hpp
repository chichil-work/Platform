#pragma once

#include "InfobaseManager.hpp"

namespace platform::server {

// Все модули, с которыми собран сервер. На этапе 5 их заменят загружаемые модули.
Configuration installedModules();

} // namespace platform::server
