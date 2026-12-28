#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <vector>

namespace platform::kernel {

// Общая часть модуля (D-055): то, что нужно и клиенту, и серверу.
class PLATFORM_KERNEL_EXPORT Module {
public:
    virtual ~Module() = default;

    // Имя и зависимости.
    virtual ModuleDescriptor descriptor() const = 0;
    // Свои Record, по одному на файл.
    virtual std::vector<RecordDescriptor> records() const = 0;
    // Поля и табличные части в Record других модулей (D-020). По умолчанию их нет.
    virtual void extend(SchemaBuilder& /*builder*/) const {}
    // Проверка записи перед сохранением (D-119): ошибки по полям, пусто - можно сохранять. Её
    // выполняет клиент до отправки и ещё раз сервер, поэтому ответ зависит только от самой записи.
    // Вызывается для записей всех Record базы, свои модуль узнаёт по record.descriptor().name.
    // Обязательные поля уже заполнены. Если меняется только пометка удаления, не вызывается.
    virtual std::vector<ValidationError> check(const Record& /*record*/) const { return {}; }
};

// Добавляет описание модуля, его Record, затем расширения.
PLATFORM_KERNEL_EXPORT void addModule(SchemaBuilder& builder, const Module& module);
// Схема из модулей в этом порядке: зависимости раньше зависящих. Проверки модулей входят в неё,
// поэтому модули должны жить дольше схемы и её копий.
PLATFORM_KERNEL_EXPORT Schema buildSchema(const std::vector<const Module*>& modules);

} // namespace platform::kernel
