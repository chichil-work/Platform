#pragma once

#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <vector>

namespace platform::kernel {

// Общая часть модуля (D-055): то, что нужно и клиенту, и серверу.
class Module {
public:
    virtual ~Module() = default;

    // Имя и зависимости.
    virtual ModuleDescriptor descriptor() const = 0;
    // Свои Record, по одному на файл.
    virtual std::vector<RecordDescriptor> records() const = 0;
    // Поля и табличные части в Record других модулей (D-020). По умолчанию их нет.
    virtual void extend(SchemaBuilder& /*builder*/) const {}
};

// Добавляет описание модуля, его Record, затем расширения.
void addModule(SchemaBuilder& builder, const Module& module);
// Схема из модулей в этом порядке: зависимости раньше зависящих.
Schema buildSchema(const std::vector<const Module*>& modules);

} // namespace platform::kernel
