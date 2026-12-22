#pragma once

#include "InfobaseManager.hpp"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace platform::server {

// Базы, открытые работающим сервером. К закрытой базе может прийти клиент: тогда она проверяется
// ещё раз и открывается, если администратор её уже обновил (D-072). Так же открывается база,
// созданная после запуска. Вызывать можно из разных потоков.
class InfobaseRegistry {
public:
    // Строка в вывод сервера.
    using Log = std::function<void(const std::string&)>;

    enum class Refusal {
        None,
        // Базы нет в списке.
        NotFound,
        // Таблицы не обновлены под версию сервера.
        NotUpdated,
        // База не открывается по другой причине.
        Unavailable,
        // Прямо сейчас проверяется закрытая база, эта или другая.
        Checking
    };

    struct Attempt {
        // nullptr, если refusal не None.
        std::shared_ptr<OpenInfobase> infobase = nullptr;
        Refusal refusal = Refusal::Unavailable;
    };

    // manager должен жить дольше. Пока реестр работает, manager больше никто не вызывает.
    InfobaseRegistry(InfobaseManager& manager, std::size_t poolSize,
                     std::vector<std::unique_ptr<OpenInfobase>> opened, Log log);

    // Проверка закрытой базы долгая: в сетевом потоке не вызывать. Нет связи с PostgreSQL -
    // StorageError.
    Attempt open(const std::string& name);

    // Закрывает базы. Вызывать, когда клиентов уже нет.
    void clear();

private:
    std::shared_ptr<OpenInfobase> find(const std::string& name);

    InfobaseManager& manager_;
    std::size_t poolSize_;
    Log log_;
    // Закрытые базы проверяются по одной: клиенты не займут этим все рабочие потоки.
    std::mutex checking_;
    std::mutex mutex_;
    std::map<std::string, std::shared_ptr<OpenInfobase>> opened_;
};

} // namespace platform::server
