#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/Module.hpp>
#include <platform/passport/ModuleLoader.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace platform::client {

// Общие части модулей, с которыми работает клиент (D-118).
struct ClientModules {
    // Каталог, откуда они взяты, и что в нём не подошло.
    passport::CatalogReport catalog;
    // platform и загруженные модули, зависимости раньше зависящих.
    std::vector<const kernel::Module*> modules;
};

// Клиентские части модулей, их берёт клиент с окнами (D-149). Qt этой библиотеке не нужен.
struct ClientParts {
    std::string buildKey;
    passport::TakeClientPart take;
};

// Негодный модуль не мешает: пока он не понадобится базе, клиент без него обходится.
ClientModules loadClientModules(const std::filesystem::path& folder,
                                const std::optional<ClientParts>& parts = {});

// Собирает схему базы из модулей, которые назвал сервер (D-116). Какого-то из них у клиента нет -
// ServerError с кодом SchemaMismatch, в тексте - каких и почему.
SchemaOf schemaFrom(ClientModules modules);

} // namespace platform::client
