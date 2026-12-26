#pragma once

#include <platform/kernel/Module.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/Reorganization.hpp>

#include <vector>

namespace platform::storage {

// Серверная часть модуля (D-055): на клиент не попадает. Общую часть держит, а не наследует:
// клиенту достаётся только она. На этапе 6 сюда добавятся события "перед записью" и
// "после записи" (D-070).
class PLATFORM_STORAGE_EXPORT ServerModule {
public:
    virtual ~ServerModule() = default;

    // Общая часть.
    virtual const kernel::Module& shared() const = 0;
    // Версия и обработчики обновления (D-049). updates().module - имя этого модуля.
    virtual ModuleUpdates updates() const = 0;
    // Демо-данные для add-demo-data, schema - со всеми модулями. По умолчанию их нет.
    virtual std::vector<AuthoredCommit> demoData(const kernel::Schema& /*schema*/) const {
        return {};
    }
};

} // namespace platform::storage
