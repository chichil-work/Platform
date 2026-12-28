#pragma once

#include <platform/kernel/Schema.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/Reorganization.hpp>
#include <platform/storage/ServerModule.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace platform::server {

// Всё, что модули дают базе.
struct Configuration {
    kernel::Schema schema;
    // Версии и обработчики обновления. Модулю без них достаётся версия 1.
    std::vector<storage::ModuleUpdates> modules;
    // Демо-данные модулей для команды add-demo-data: пакеты в порядке сохранения. Строятся
    // только этой командой, чтобы ошибка в них не мешала запуску сервера. Пусто - их нет.
    std::function<std::vector<storage::AuthoredCommit>(const kernel::Schema&)> demoData = {};
    // Чьи обработчики работают при сохранении (D-119): зависимости раньше зависящих.
    std::vector<const storage::ServerModule*> handlers = {};
};

// Набор модулей одной базы (D-116).
struct ModuleSet {
    // nullptr - набор не собрать, причины в problems.
    std::shared_ptr<const Configuration> configuration = nullptr;
    std::vector<std::string> problems = {};
    // Файл настроек базы, которым набор меняют. Пусто - набор не меняется.
    std::string file = {};
    // Файла нет, набор взят из самой базы.
    bool fromInfobase = false;
};

// Какие модули у какой базы. Вызывать можно из разных потоков.
class InfobaseModules {
public:
    virtual ~InfobaseModules() = default;

    // stored - модули, записанные в базе. У новой базы их нет. Исключений не бросает: причина
    // касается одной этой базы, остальные работают.
    virtual ModuleSet select(const std::string& infobase,
                             const std::vector<std::string>& stored) const = 0;
    // Версия модуля на сервере. nullopt - такого модуля нет.
    virtual std::optional<int> version(const std::string& module) const = 0;
};

} // namespace platform::server
