#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <cstddef>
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
};

// Добавляет описание модуля, его Record, затем расширения.
PLATFORM_KERNEL_EXPORT void addModule(SchemaBuilder& builder, const Module& module);
// Схема из модулей в этом порядке: зависимости раньше зависящих.
PLATFORM_KERNEL_EXPORT Schema buildSchema(const std::vector<const Module*>& modules);
// Порядок для buildSchema: номера modules, где зависимости раньше зависящих, а в остальном
// порядок прежний. KernelError, если зависимости нет среди modules или модули зависят друг от
// друга по кругу.
PLATFORM_KERNEL_EXPORT std::vector<std::size_t>
dependencyOrder(const std::vector<ModuleDescriptor>& modules);

} // namespace platform::kernel
