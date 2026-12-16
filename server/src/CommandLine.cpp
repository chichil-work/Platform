#include "CommandLine.hpp"

#include <exception>
#include <ostream>

namespace platform::server {

namespace {

constexpr const char* kAllowDataLoss = "--allow-data-loss";

constexpr const char* kHelp =
    "Использование:\n"
    "  platform_server                         запустить сервер\n"
    "  platform_server create-infobase ИМЯ     создать информационную базу\n"
    "  platform_server list-infobases          показать информационные базы\n"
    "  platform_server update-infobase ИМЯ     реорганизовать таблицы базы\n"
    "      --allow-data-loss                   разрешить удаление данных, о котором\n"
    "                                          предупредил сервер\n"
    "  platform_server draft-migration         для разработчика модулей: заготовка шага миграции\n"
    "  platform_server help                    показать эту справку\n";

void printLosses(const InfobaseStatus& status, std::ostream& output) {
    for (const storage::DataLoss& loss : status.report.losses) {
        output << "    " << loss.step << ": таблица " << loss.table;
        if (loss.column.empty()) {
            output << " целиком, строк: " << loss.count << '\n';
        } else {
            output << ", колонка " << loss.column << ", заполнено значений: " << loss.count << '\n';
        }
    }
}

void printStatus(const InfobaseStatus& status, std::ostream& output) {
    const std::string& name = status.infobase.name;
    switch (status.state) {
    case InfobaseState::Ready:
        output << name << ": готова\n";
        for (const std::string& step : status.report.applied) {
            output << "    выполнен шаг " << step << '\n';
        }
        if (!status.report.losses.empty()) {
            output << "  Удалены данные:\n";
            printLosses(status, output);
        }
        return;
    case InfobaseState::NeedsConfirmation:
        output << name << ": закрыта, реорганизация удалит данные\n";
        printLosses(status, output);
        output << "  База пока не изменена. Сделайте резервную копию и подтвердите:\n"
               << "    platform_server update-infobase " << name << ' ' << kAllowDataLoss << '\n';
        return;
    case InfobaseState::TablesDiffer:
        output << name << ": закрыта, таблицы не совпадают с описанием Record, база не изменена\n";
        for (const std::string& difference : status.differences) {
            output << "    " << difference << '\n';
        }
        output << "  Нужен новый шаг миграции. Получить его заготовку:\n"
               << "    platform_server draft-migration\n";
        return;
    case InfobaseState::Failed:
        output << name << ": закрыта, реорганизация не удалась, база не изменена\n"
               << "    " << status.error << '\n';
        return;
    }
}

int startServer(InfobaseManager& manager, std::ostream& output) {
    const std::vector<InfobaseStatus> statuses = manager.updateAll();
    if (statuses.empty()) {
        output << "Информационных баз нет. Создать: platform_server create-infobase ИМЯ\n";
    }
    for (const InfobaseStatus& status : statuses) {
        printStatus(status, output);
    }
    return 0;
}

int createInfobase(const std::string& name, InfobaseManager& manager, std::ostream& output) {
    manager.create(name);
    output << "Информационная база " << name << " создана\n";
    return 0;
}

int listInfobases(InfobaseManager& manager, std::ostream& output) {
    for (const Infobase& infobase : manager.list()) {
        output << infobase.name << '\n';
    }
    return 0;
}

int updateInfobase(const std::string& name, DataLossPolicy policy, InfobaseManager& manager,
                   std::ostream& output) {
    const InfobaseStatus status = manager.update(name, policy);
    printStatus(status, output);
    return status.state == InfobaseState::Ready ? 0 : 1;
}

int draftMigration(InfobaseManager& manager, std::ostream& output) {
    const std::string draft = manager.draftMigrations();
    if (draft.empty()) {
        output << "Шаги миграций соответствуют описаниям Record, новый шаг не нужен\n";
    } else {
        output << draft;
    }
    return 0;
}

} // namespace

int runCommand(const std::vector<std::string>& arguments, InfobaseManager& manager,
               std::ostream& output, std::ostream& errors) {
    try {
        if (arguments.empty()) {
            return startServer(manager, output);
        }
        const std::string& command = arguments[0];
        if (command == "help" && arguments.size() == 1) {
            output << kHelp;
            return 0;
        }
        if (command == "list-infobases" && arguments.size() == 1) {
            return listInfobases(manager, output);
        }
        if (command == "create-infobase" && arguments.size() == 2) {
            return createInfobase(arguments[1], manager, output);
        }
        if (command == "update-infobase" && arguments.size() == 2) {
            return updateInfobase(arguments[1], DataLossPolicy::Ask, manager, output);
        }
        if (command == "update-infobase" && arguments.size() == 3 &&
            arguments[2] == kAllowDataLoss) {
            return updateInfobase(arguments[1], DataLossPolicy::Allow, manager, output);
        }
        if (command == "draft-migration" && arguments.size() == 1) {
            return draftMigration(manager, output);
        }
        errors << "Неверная команда\n" << kHelp;
    } catch (const std::exception& error) {
        errors << error.what() << '\n';
    }
    return 1;
}

} // namespace platform::server
