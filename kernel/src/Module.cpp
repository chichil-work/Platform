#include <platform/kernel/Error.hpp>
#include <platform/kernel/Module.hpp>

#include <algorithm>
#include <set>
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
    }
    return std::move(builder).build();
}

std::vector<std::size_t> dependencyOrder(const std::vector<ModuleDescriptor>& modules) {
    std::set<std::string> known;
    for (const ModuleDescriptor& module : modules) {
        known.insert(module.name);
    }
    for (const ModuleDescriptor& module : modules) {
        for (const std::string& dependency : module.dependencies) {
            if (known.count(dependency) == 0) {
                throw KernelError("Модуль " + module.name + " зависит от модуля " + dependency +
                                  ", которого нет на сервере");
            }
        }
    }

    std::vector<std::size_t> order;
    order.reserve(modules.size());
    std::vector<bool> placed(modules.size(), false);
    std::set<std::string> names;
    const auto isPlaced = [&names](const std::string& name) { return names.count(name) != 0; };
    while (order.size() < modules.size()) {
        // Первый из оставшихся, чьи зависимости уже поставлены.
        std::size_t next = 0;
        while (next < modules.size() &&
               (placed[next] || !std::all_of(modules[next].dependencies.begin(),
                                             modules[next].dependencies.end(), isPlaced))) {
            ++next;
        }
        if (next == modules.size()) {
            std::string rest;
            for (std::size_t i = 0; i < modules.size(); ++i) {
                if (!placed[i]) {
                    rest += (rest.empty() ? "" : ", ") + modules[i].name;
                }
            }
            throw KernelError("Модули зависят друг от друга по кругу: " + rest);
        }
        placed[next] = true;
        names.insert(modules[next].name);
        order.push_back(next);
    }
    return order;
}

} // namespace platform::kernel
