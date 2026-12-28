#pragma once

#include <platform/kernel/Module.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/Reorganization.hpp>
#include <platform/storage/SaveEvents.hpp>

#include <vector>

namespace platform::storage {

// Серверная часть модуля (D-055): на клиент не попадает. Общую часть держит, а не наследует:
// клиенту достаётся только она.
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

    // События сохранения (D-119): для каждой изменённой записи любого Record базы, свои модуль
    // узнаёт по event.record.descriptor().name. Модули - по порядку зависимостей. Вернуть ошибки
    // по полям - отказать в сохранении всего пакета: их увидит пользователь. Исключение - ошибка
    // модуля: пакет тоже отменяется, а в журнале сервера остаётся имя модуля. Вызываются и из
    // нескольких потоков сразу, поэтому своего состояния у модуля быть не должно. Другие записи
    // обработчик только читает.
    virtual std::vector<kernel::ValidationError> beforeSave(const BeforeSave& /*event*/) const {
        return {};
    }
    virtual std::vector<kernel::ValidationError> afterSave(const AfterSave& /*event*/) const {
        return {};
    }
};

} // namespace platform::storage
