#include <platform/kernel/Module.hpp>

#include <string>
#include <utility>

namespace platform::kernel {

void addModule(SchemaBuilder& builder, const Module& module) {
    ModuleDescriptor descriptor = module.descriptor();
    const std::string name = descriptor.name;
    builder.addModule(std::move(descriptor));
    for (RecordDescriptor& record : module.records()) {
        builder.addRecord(name, std::move(record));
    }
    module.extend(builder);
}

Schema buildSchema(const std::vector<const Module*>& modules) {
    SchemaBuilder builder;
    for (const Module* module : modules) {
        addModule(builder, *module);
        builder.addChecks(*module);
    }
    return std::move(builder).build();
}

} // namespace platform::kernel
