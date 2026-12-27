#include <platform/example/ExampleServerModule.hpp>
#include <platform/storage/ModuleEntry.hpp>

// Общая часть - в своей библиотеке, из неё видна только эта точка входа.
extern "C" const platform::kernel::Module* platform_shared_module_example();

namespace platform::example {

const kernel::Module& ExampleServerModule::shared() const {
    return *platform_shared_module_example();
}

// Таблицы сервер приводит к описаниям Record сам. Здесь версия данных и обработчики того, что не
// сводится к одному полю: пока их нет.
storage::ModuleUpdates ExampleServerModule::updates() const {
    return {"example", 1, {}};
}

} // namespace platform::example

PLATFORM_SERVER_MODULE(example, platform::example::ExampleServerModule)
