#pragma once

#include "InfobaseManager.hpp"
#include <platform/storage/ServerModule.hpp>

#include <vector>

namespace platform::server {

// Схема, обновления и демо-данные модуля platform и всех модулей, с которыми собран сервер
// (D-058). StorageError, если модуль собран с другой версией ABI или его зависимостей нет.
Configuration installedModules();

// Те же модули, зависимости раньше зависящих, в остальном - в прежнем порядке. StorageError,
// если зависимости нет среди modules или модули зависят друг от друга по кругу.
std::vector<const storage::ServerModule*>
orderByDependencies(std::vector<const storage::ServerModule*> modules);

} // namespace platform::server
