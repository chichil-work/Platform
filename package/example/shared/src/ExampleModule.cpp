#include <platform/example/ExampleModule.hpp>
#include <platform/kernel/ModuleEntry.hpp>

namespace platform::example {

// Имя модуля и модули, от которых он зависит.
kernel::ModuleDescriptor ExampleModule::descriptor() const {
    return {"example", {"platform"}};
}

} // namespace platform::example

PLATFORM_SHARED_MODULE(example, platform::example::ExampleModule)
