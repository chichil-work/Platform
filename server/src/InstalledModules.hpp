#pragma once

#include "InfobaseManager.hpp"

namespace platform::server {

// Схема, обновления и демо-данные модуля platform и всех модулей, с которыми собран сервер
// (D-058). StorageError, если модуль собран с другой версией ABI; KernelError, если его
// зависимостей нет или модули зависят друг от друга по кругу.
Configuration installedModules();

} // namespace platform::server
