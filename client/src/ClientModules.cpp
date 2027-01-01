#include <platform/client/ClientModules.hpp>
#include <platform/kernel/BuildKey.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Version.hpp>

#include <algorithm>
#include <string>
#include <utility>

namespace platform::client {

namespace {

// Почему модулем name нельзя пользоваться.
std::string problemOf(const passport::CatalogReport& catalog, const std::string& name) {
    const passport::ModuleReport* report = catalog.find(name);
    return report == nullptr || report->problems.empty()
               ? "модуля " + name + " нет в каталоге " + catalog.folder.string()
               : "модуль " + name + " не загружен: " + report->problems.front();
}

} // namespace

ClientModules loadClientModules(const std::filesystem::path& folder,
                                const std::optional<ClientParts>& parts) {
    static const kernel::PlatformModule platformModule{};
    std::vector<const kernel::Module*> modules = {&platformModule};
    passport::Host client{.version = passport::Version::parse(kernel::version()).value(),
                          .sharedKey = PLATFORM_KERNEL_BUILD_KEY};
    if (parts) {
        client.clientKey = parts->buildKey;
    }
    const auto take = [&modules](const passport::CatalogModule&, const kernel::Module& shared) {
        std::vector<const kernel::Module*> extended = modules;
        extended.push_back(&shared);
        // Схема с ним получается, иначе исключение.
        kernel::buildSchema(extended);
        modules = std::move(extended);
    };
    passport::CatalogReport catalog = passport::loadCatalog(
        folder, client, take, parts ? parts->take : passport::TakeClientPart{});
    return {.catalog = std::move(catalog), .modules = std::move(modules)};
}

SchemaOf schemaFrom(ClientModules modules) {
    return [client = std::move(modules)](const std::vector<std::string>& names) {
        std::vector<const kernel::Module*> selected;
        std::string problems;
        for (const std::string& name : names) {
            const auto found = std::find_if(
                client.modules.begin(), client.modules.end(),
                [&name](const kernel::Module* item) { return item->descriptor().name == name; });
            if (found != client.modules.end()) {
                selected.push_back(*found);
            } else {
                problems += (problems.empty() ? "" : "; ") + problemOf(client.catalog, name);
            }
        }
        if (!problems.empty()) {
            throw ServerError(protocol::ErrorCode::SchemaMismatch,
                              "Клиенту не хватает модулей этой базы: " + problems +
                                  ". Нужен клиент из поставки этого сервера");
        }
        return kernel::buildSchema(selected);
    };
}

} // namespace platform::client
