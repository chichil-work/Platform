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
// созданная после запуска. База, потерявшая блокировку таблиц, убирается из открытых и дальше
// считается закрытой (D-082). Вызывать можно из разных потоков.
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
    // serverLock - блокировка списка баз от InfobaseManager::lockServer, nullptr - за списком не
    // следить.
    InfobaseRegistry(InfobaseManager& manager, std::size_t poolSize,
                     std::vector<std::unique_ptr<OpenInfobase>> opened,
                     std::unique_ptr<storage::Connection> serverLock, Log log);

    // Проверка закрытой базы долгая: в сетевом потоке не вызывать. Нет связи с PostgreSQL -
    // StorageError.
    Attempt open(const std::string& name);

    // infobase->checkLock(); потерянную базу убирает из открытых и пишет об этом в вывод.
    // Обращается к СУБД: в сетевом потоке не вызывать.
    bool check(const std::shared_ptr<OpenInfobase>& infobase);
    // check для всех открытых баз, затем блокировка списка: потерянную берёт заново, а пока это не
    // удаётся, базы закрыты и не открываются. Долгая: в сетевом потоке не вызывать.
    void checkConnections();

    // Закрывает базы и отпускает список. Вызывать, когда клиентов уже нет.
    void clear();

private:
    std::shared_ptr<OpenInfobase> find(const std::string& name);
    // Убирает потерянную базу. Строка в вывод - только у того, кто убрал.
    void forget(const std::shared_ptr<OpenInfobase>& lost);
    void checkServerLock();
    // Закрывает все открытые базы, report - писать о каждой.
    void closeAll(bool report);
    void logLost(const std::string& name);

    InfobaseManager& manager_;
    std::size_t poolSize_;
    Log log_;
    // Отдельно от serverLock_: тот пуст и после потери блокировки.
    const bool watchesList_;
    // Для serverLock_ и listTaken_.
    std::mutex listMutex_;
    // Объявлена раньше баз: отпускается после них.
    std::unique_ptr<storage::Connection> serverLock_;
    // Список занял другой сервер, и об этом уже написано.
    bool listTaken_ = false;
    // Закрытые базы проверяются по одной: клиенты не займут этим все рабочие потоки. Под ним же -
    // все обращения к manager_ и listLost_.
    std::mutex checking_;
    // Блокировки списка нет: базы не открываются.
    bool listLost_ = false;
    std::mutex mutex_;
    std::map<std::string, std::shared_ptr<OpenInfobase>> opened_;
};

} // namespace platform::server
