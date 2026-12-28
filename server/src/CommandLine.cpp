#include "CommandLine.hpp"

#include "InfobaseRegistry.hpp"
#include "NetworkServer.hpp"
#include "ServerProcess.hpp"
#include <platform/kernel/Version.hpp>
#include <platform/storage/BuildKey.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <exception>
#include <iomanip>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace platform::server {

namespace {

constexpr const char* kAllowDataLoss = "--allow-data-loss";
constexpr const char* kOverwrite = "--overwrite";
constexpr const char* kLocale = "--locale";
constexpr const char* kAll = "--all";
constexpr const char* kForce = "--force";
constexpr const char* kForeground = "--foreground";

constexpr const char* kHelp =
    "Использование: platform_server [--config ФАЙЛ] [КОМАНДА]\n"
    "  --config ФАЙЛ   файл настроек, по умолчанию /etc/platform/server.conf\n"
    "\n"
    "  platform_server run                     запустить сервер: открыть базы, которым не нужно\n"
    "                                          обновление, и принимать клиентов в фоне;\n"
    "                                          терминал свободен\n"
    "      --foreground                        не уходить в фон: работать в терминале до Ctrl+C\n"
    "  platform_server status                  показать, работает ли сервер\n"
    "  platform_server stop                    остановить работающий сервер\n"
    "      --force                             завершить сразу, если он не отвечает\n"
    "  platform_server check-modules           показать модули сервера и чем не подходят те,\n"
    "                                          которые он не загрузил\n"
    "  platform_server check-delivery          проверить поставку: целы ли файлы сервера и\n"
    "                                          клиентов, все ли модули получат клиенты\n"
    "  platform_server create-infobase ИМЯ     создать информационную базу; её модули задаёт\n"
    "                                          файл infobases/ИМЯ.conf рядом с файлом настроек\n"
    "      --locale ЯЗЫК                       язык сортировки, по умолчанию ru-RU\n"
    "  platform_server list-infobases          показать информационные базы\n"
    "  platform_server drop-infobase ИМЯ       показать, что будет удалено\n"
    "      --allow-data-loss                   удалить базу безвозвратно\n"
    "  platform_server backup-infobase ИМЯ ФАЙЛ\n"
    "                                          сделать резервную копию базы, в том числе\n"
    "                                          работающей\n"
    "  platform_server restore-infobase ИМЯ ФАЙЛ\n"
    "                                          восстановить базу из копии; если база ИМЯ\n"
    "                                          есть - показать, что будет заменено\n"
    "      --allow-data-loss                   заменить данные базы копией\n"
    "  platform_server update-infobase ИМЯ     реорганизовать таблицы базы, включить и\n"
    "                                          выключить модули по её файлу настроек\n"
    "      --allow-data-loss                   разрешить изменение значений и выключение\n"
    "                                          модулей, о которых предупредил сервер\n"
    "  platform_server update-infobase --all   реорганизовать все базы\n"
    "  platform_server purge-deleted ИМЯ       показать удалённые колонки и таблицы\n"
    "      --allow-data-loss                   удалить их окончательно\n"
    "  platform_server deleted-columns ИМЯ     показать удалённые колонки и поля для переноса\n"
    "  platform_server move-column ИМЯ ТАБЛИЦА КОЛОНКА ПОЛЕ\n"
    "                                          показать, что перенесётся из колонки в поле\n"
    "      --overwrite                         и в заполненные поля, где значение другое\n"
    "      --allow-data-loss                   перенести\n"
    "  platform_server add-demo-data ИМЯ       добавить демо-данные модулей\n"
    "  platform_server set-password ИМЯ ЛОГИН  задать пароль пользователя базы; пароль\n"
    "                                          спрашивается в терминале\n"
    "  platform_server help                    показать эту справку\n";

void printLosses(const InfobaseStatus& status, std::ostream& output) {
    for (const storage::DataLoss& loss : status.report.losses) {
        output << "    " << loss.table << '.' << loss.column;
        if (loss.kept.empty()) {
            output << ": строк без записи-владельца: " << loss.count << '\n';
        } else {
            output << ": значений: " << loss.count << ", прежние в " << loss.table << '.'
                   << loss.kept << '\n';
        }
    }
}

void printDeleted(const std::vector<storage::DeletedObject>& objects, std::ostream& output) {
    for (const storage::DeletedObject& object : objects) {
        if (object.column.empty()) {
            output << "    таблица " << object.table << " (была " << object.originalName << ")";
        } else if (object.reason == storage::DeletionReason::TypeChange) {
            output << "    колонка " << object.table << '.' << object.column << " (копия "
                   << object.originalName << " до смены типа)";
        } else {
            output << "    колонка " << object.table << '.' << object.column << " (было "
                   << object.originalName << ")";
        }
        output << ", удалена " << object.deletedAt.toString() << ", "
               << (object.column.empty() ? "строк: " : "значений: ") << object.count << '\n';
    }
}

std::string joined(const std::vector<std::string>& names, const char* separator) {
    std::string text;
    for (const std::string& name : names) {
        text += (text.empty() ? "" : separator) + name;
    }
    return text;
}

// "platform, trade"
std::string moduleNames(const Configuration& configuration) {
    std::vector<std::string> names;
    for (const kernel::ModuleDescriptor& module : configuration.schema.modules()) {
        names.push_back(module.name);
    }
    return joined(names, ", ");
}

// Что ждёт подтверждения: выключение модулей, изменение значений или всё сразу.
void printQuestion(const InfobaseStatus& status, std::ostream& output) {
    const std::string& name = status.infobase.name;
    if (status.disabledModules.empty()) {
        output << name << ": закрыта, реорганизация изменит значения\n";
        printLosses(status, output);
        output << "  База пока не изменена. Прежние значения сохранятся в удалённых колонках.\n";
        return;
    }
    output << name << ": закрыта, модули будут выключены: " << joined(status.disabledModules, ", ")
           << '\n';
    for (const std::string& action : status.report.actions) {
        output << "    " << action << '\n';
    }
    if (!status.report.losses.empty()) {
        output << "  Изменятся значения:\n";
        printLosses(status, output);
    }
    output
        << "  База пока не изменена. Данные этих модулей останутся в ней удалёнными и вернутся,\n"
        << "  если включить модули снова. Окончательно их удаляет purge-deleted.\n";
}

void printStatus(const InfobaseStatus& status, std::ostream& output) {
    const std::string& name = status.infobase.name;
    switch (status.state) {
    case InfobaseState::Ready:
        output << name << ": готова\n";
        if (status.modules.fromInfobase) {
            output << "    файла " << status.modules.file
                   << " нет, модули прежние: " << moduleNames(*status.modules.configuration)
                   << '\n';
        }
        for (const std::string& action : status.report.actions) {
            output << "    " << action << '\n';
        }
        if (!status.report.losses.empty()) {
            output << "  Изменены значения:\n";
            printLosses(status, output);
        }
        return;
    case InfobaseState::NeedsConfirmation:
        printQuestion(status, output);
        output << "  Сделайте резервную копию и подтвердите:\n"
               << "    platform_server update-infobase " << name << ' ' << kAllowDataLoss << '\n';
        return;
    case InfobaseState::TablesDiffer:
        output << name << ": закрыта, после реорганизации таблицы не совпали с описанием Record, "
               << "база не изменена\n";
        for (const std::string& difference : status.differences) {
            output << "    " << difference << '\n';
        }
        output << "  Это ошибка платформы, сообщите разработчику\n";
        return;
    case InfobaseState::Failed:
        output << name << ": закрыта, реорганизация не удалась, база не изменена\n"
               << "    " << status.error << '\n';
        return;
    case InfobaseState::Busy:
        output << name << ": занята работающим сервером (platform_server run), база не изменена\n";
        return;
    case InfobaseState::NeedsUpdate:
        output << name << ": закрыта, нужно обновление\n";
        for (const std::string& action : status.report.actions) {
            output << "    " << action << '\n';
        }
        if (!status.report.losses.empty()) {
            output << "  Изменятся значения:\n";
            printLosses(status, output);
        }
        output << "  Сделайте резервную копию и обновите: platform_server update-infobase " << name
               << '\n';
        return;
    case InfobaseState::WrongModules:
        output << name << ": закрыта, набор её модулей не собрать, база не изменена\n";
        for (const std::string& problem : status.modules.problems) {
            output << "    " << problem << '\n';
        }
        output << "  Модули сервера покажет platform_server check-modules\n"
               << "  Модули базы задаёт строка modules в файле " << status.modules.file << '\n';
        return;
    }
}

int updateAll(InfobaseManager& manager, std::ostream& output) {
    const std::vector<InfobaseStatus> statuses = manager.updateAll();
    if (statuses.empty()) {
        output << "Информационных баз нет. Создать: platform_server create-infobase ИМЯ\n";
    }
    bool ready = true;
    for (const InfobaseStatus& status : statuses) {
        printStatus(status, output);
        ready = ready && status.state == InfobaseState::Ready;
    }
    return ready ? 0 : 1;
}

std::string processText(const ServerProcess& process) {
    return "процесс " + std::to_string(process.id) +
           (process.host.empty() ? "" : " на машине " + process.host);
}

// "2026-12-25 21:35:10" по часам этой машины.
std::string localTime(std::chrono::system_clock::time_point time) {
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    std::tm parts{};
    localtime_r(&seconds, &parts);
    std::ostringstream text;
    text << std::put_time(&parts, "%Y-%m-%d %H:%M:%S");
    return text.str();
}

void printLines(const std::vector<std::string>& lines, std::ostream& output) {
    for (const std::string& line : lines) {
        output << "    " << line << '\n';
    }
}

// "linux-x86_64 0.0.1-3fa9c12e, windows-x86_64 0.0.1-51b07d44"
std::string clientVersions(const Delivery& delivery) {
    std::vector<std::string> versions;
    for (const DeliveredClient& client : delivery.clients) {
        versions.push_back(client.target + ' ' + client.version);
    }
    return joined(versions, ", ");
}

// Печатает, что с поставкой. false - с такой работать нельзя.
bool printDelivery(const Delivery& delivery, std::ostream& output, std::ostream& errors) {
    if (!delivery.problems.empty()) {
        errors << "Поставка " << delivery.folder.string() << " испорчена, сервер не запущен\n";
        printLines(delivery.problems, errors);
        errors << "Распакуйте архив платформы заново, в новый каталог\n";
        return false;
    }
    if (!delivery.version.empty()) {
        output << "Поставка: " << delivery.version << "\nКлиенты: " << clientVersions(delivery)
               << '\n';
    }
    if (!delivery.warnings.empty()) {
        output << "Модули, которых не получат клиенты:\n";
        printLines(delivery.warnings, output);
    }
    return true;
}

int runServer(InfobaseManager& manager, const RunEnvironment& environment, std::ostream& output,
              std::ostream& errors) {
    const Settings& settings = environment.settings;
    output << "Platform server " << kernel::version() << '\n'
           << "Настройки: "
           << (settings.loaded ? settings.path
                               : "файла " + settings.path + " нет, значения по умолчанию")
           << '\n';
    const Delivery* const delivery = environment.delivery.get();
    if (delivery != nullptr && !printDelivery(*delivery, output, errors)) {
        return 1;
    }
    // Объявлена раньше баз: отпускается после них. Дальше ею владеет реестр.
    std::unique_ptr<storage::Connection> serverLock = manager.lockServer();
    if (!serverLock) {
        const std::optional<ServerProcess> running = manager.runningServer();
        errors << "Сервер уже запущен: список информационных баз держит "
               << (running && running->id != 0 ? processText(*running)
                                               : "другой процесс platform_server run")
               << "\nОстановить его: platform_server stop\n";
        return 1;
    }
    OpenedInfobases opened = manager.openAll(settings.poolSize);
    if (opened.statuses.empty()) {
        output << "Информационных баз нет. Создать: platform_server create-infobase ИМЯ\n";
    }
    bool needsUpdate = false;
    for (const InfobaseStatus& status : opened.statuses) {
        printStatus(status, output);
        needsUpdate = needsUpdate || status.state == InfobaseState::NeedsUpdate;
    }
    if (needsUpdate) {
        output << "Обновить все закрытые базы: platform_server update-infobase " << kAll << '\n';
    }
    const std::size_t openCount = opened.infobases.size();
    std::mutex outputMutex;
    // Вывод уже идёт в файл: там нужно время каждой строки.
    bool detached = false;
    const auto log = [&output, &outputMutex, &detached](const std::string& line) {
        const std::lock_guard lock(outputMutex);
        if (detached) {
            output << localTime(std::chrono::system_clock::now()) << ' ';
        }
        output << line << std::endl;
    };
    InfobaseRegistry registry(manager, settings.poolSize, std::move(opened.infobases),
                              std::move(serverLock), log);
    std::unique_ptr<NetworkServer> network;
    if (settings.network.enabled()) {
        network = std::make_unique<NetworkServer>(settings.network, registry, log,
                                                  NetworkTimeouts{}, environment.delivery);
    }
    const std::string started = "Сервер работает, открыто баз: " + std::to_string(openCount) +
                                ", " + processText(parseConnectionName(processConnectionName()));
    const std::string access = network ? "Клиенты подключаются по адресу " + network->address()
                                       : "Сеть выключена: в настройках нет certificate и key";
    log(started + (environment.background ? ". Остановить: platform_server stop"
                                          : ". Остановить: Ctrl+C или platform_server stop"));
    log(access);
    if (network) {
        network->start();
    }
    if (environment.background) {
        log("Журнал: " + environment.background->log);
        {
            const std::lock_guard lock(outputMutex);
            environment.background->detach();
            detached = true;
        }
        log(started + (delivery != nullptr && !delivery->version.empty()
                           ? ", поставка " + delivery->version
                           : ", сборка " + std::string(kernel::version())));
        log(access);
    }
    environment.waitForStop();
    if (network) {
        network->stop();
    }
    registry.clear();
    log("Сервер остановлен");
    return 0;
}

int showStatus(InfobaseManager& manager, std::ostream& output) {
    const std::optional<ServerProcess> server = manager.runningServer();
    if (!server) {
        output << "Сервер не запущен\n";
        return 1;
    }
    output << "Сервер работает: "
           << (server->id == 0 ? "номер процесса неизвестен" : processText(*server));
    if (server->since) {
        output << ", с "
               << localTime(std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                      server->since->timePoint()));
    }
    output << '\n';
    if (!server->delivery.empty()) {
        output << "Поставка: " << server->delivery << '\n';
    }
    std::vector<std::string> open;
    std::vector<std::string> closed;
    for (const Infobase& infobase : manager.list()) {
        (manager.isHeld(infobase) ? open : closed).push_back(infobase.name);
    }
    output << "Открытые базы: " << (open.empty() ? "нет" : joined(open, ", ")) << '\n';
    if (!closed.empty()) {
        output << "Закрытые базы: " << joined(closed, ", ") << '\n';
    }
    if (const std::string file = server->local ? outputFile(server->id) : std::string();
        !file.empty()) {
        output << "Журнал: " << file << '\n';
    }
    return 0;
}

int stopServer(bool force, InfobaseManager& manager, const RunEnvironment& environment,
               std::ostream& output, std::ostream& errors) {
    const std::optional<ServerProcess> server = manager.runningServer();
    if (!server) {
        errors << "Сервер не запущен: список информационных баз никто не держит\n";
        return 1;
    }
    if (server->id == 0) {
        errors
            << "Сервер работает, но номер его процесса неизвестен: это сервер прежней версии или "
               "у него другая учётная запись PostgreSQL.\n"
               "Найти процесс на его машине: pgrep -ax platform_server\n";
        return 1;
    }
    if (!server->local) {
        errors << "Сервер работает на другой машине: " << processText(*server)
               << ". Выполните команду там\n";
        return 1;
    }
    const std::string process = processText(*server);
    output << "Останавливается " << process << std::endl;
    if (!stopProcess(server->id, force, environment.stopTimeout)) {
        errors << "Сервер ещё работает: " << process
               << ". Он дожидается начатых запросов или завис.\n"
                  "Завершить, не дожидаясь: platform_server stop "
               << kForce << '\n';
        return 1;
    }
    output << (force ? "Сервер завершён принудительно\n" : "Сервер остановлен\n");
    return 0;
}

int createInfobase(const std::string& name, const std::string& locale, InfobaseManager& manager,
                   std::ostream& output) {
    manager.create(name, locale);
    output << "Информационная база " << name << " создана, язык " << locale << '\n';
    return 0;
}

// Меньше мегабайта - в килобайтах с округлением вверх, иначе в мегабайтах.
std::string sizeText(std::uint64_t bytes) {
    constexpr std::uint64_t kKilobyte = 1024;
    constexpr std::uint64_t kMegabyte = 1024 * kKilobyte;
    if (bytes < kMegabyte) {
        return std::to_string((bytes + kKilobyte - 1) / kKilobyte) + " КБ";
    }
    return std::to_string((bytes + kMegabyte / 2) / kMegabyte) + " МБ";
}

int backupInfobase(const std::string& name, const std::string& file, InfobaseManager& manager,
                   std::ostream& output) {
    const BackupContents contents = manager.backup(name, file);
    output << "Копия информационной базы " << name << " записана в " << file << '\n'
           << "    таблиц: " << contents.tables.size() << ", строк: " << contents.rows << ", "
           << sizeText(contents.bytes) << '\n';
    return 0;
}

void printBackup(const BackupContents& contents, std::ostream& output) {
    const BackupHeader& header = contents.header;
    output << "    копия базы " << header.infobase << " от " << header.createdAt << ", сборка "
           << (header.delivery.empty() ? header.platformVersion : header.delivery)
           << ", таблиц: " << contents.tables.size() << ", строк: " << contents.rows << '\n';
}

int restoreInfobase(const std::string& name, const std::string& file, DataLossPolicy policy,
                    InfobaseManager& manager, std::ostream& output) {
    const RestoreReport report = manager.restore(name, file, policy);
    if (report.needsConfirmation) {
        output << name << ": данные будут заменены копией из " << file << '\n';
        printBackup(report.backup, output);
        if (report.currentSize) {
            output << "    сейчас в базе: " << sizeText(*report.currentSize) << '\n';
        }
        output << "  Текущие данные пропадут безвозвратно. Подтвердите:\n"
               << "    platform_server restore-infobase " << name << ' ' << file << ' '
               << kAllowDataLoss << '\n';
        return 0;
    }
    output << "Информационная база " << name
           << (report.replaces ? " заменена копией из " : " восстановлена из ") << file << '\n';
    printBackup(report.backup, output);
    printStatus(report.status, output);
    const bool usable = report.status.state == InfobaseState::Ready ||
                        report.status.state == InfobaseState::NeedsUpdate ||
                        report.status.state == InfobaseState::WrongModules;
    return usable ? 0 : 1;
}

int dropInfobase(const std::string& name, DataLossPolicy policy, InfobaseManager& manager,
                 std::ostream& output) {
    if (policy == DataLossPolicy::Allow) {
        manager.drop(name);
        output << "Информационная база " << name << " удалена\n";
        return 0;
    }
    const std::optional<std::uint64_t> size = manager.size(name);
    output << name << ": будет удалена безвозвратно\n";
    if (size) {
        output << "    данные базы, " << sizeText(*size) << '\n';
    } else {
        output << "    самой базы в PostgreSQL уже нет, из списка уберётся только имя\n";
    }
    output << "  Восстановить её можно будет только из резервной копии. Сделайте копию и "
              "подтвердите:\n"
           << "    platform_server drop-infobase " << name << ' ' << kAllowDataLoss << '\n';
    return 0;
}

int listInfobases(InfobaseManager& manager, std::ostream& output) {
    for (const Infobase& infobase : manager.list()) {
        output << infobase.name << " ("
               << (infobase.locale.empty() ? std::string("язык не задан") : infobase.locale)
               << ")\n";
    }
    return 0;
}

int updateInfobase(const std::string& name, DataLossPolicy policy, InfobaseManager& manager,
                   std::ostream& output) {
    const InfobaseStatus status = manager.update(name, policy);
    printStatus(status, output);
    return status.state == InfobaseState::Ready ? 0 : 1;
}

int purgeDeleted(const std::string& name, DataLossPolicy policy, InfobaseManager& manager,
                 std::ostream& output) {
    const std::vector<storage::DeletedObject> objects =
        policy == DataLossPolicy::Allow ? manager.purgeDeleted(name) : manager.deleted(name);
    if (objects.empty()) {
        output << name << ": удалённых данных нет\n";
        return 0;
    }
    if (policy == DataLossPolicy::Allow) {
        output << name << ": удалено окончательно\n";
        printDeleted(objects, output);
        return 0;
    }
    output << name << ": удалённые данные\n";
    printDeleted(objects, output);
    output << "  Удалить окончательно. Сделайте резервную копию и подтвердите:\n"
           << "    platform_server purge-deleted " << name << ' ' << kAllowDataLoss << '\n';
    return 0;
}

std::string moveCommand(const std::string& name, const storage::ColumnMove& move) {
    return "platform_server move-column " + name + ' ' + move.table + ' ' + move.column + ' ' +
           move.field + (move.overwrite ? std::string(" ") + kOverwrite : std::string());
}

void printCandidates(const storage::DeletedColumn& item, const std::string& name,
                     std::ostream& output) {
    const storage::DeletedObject& column = item.column;
    output << "    " << column.table << '.' << column.column
           << (column.reason == storage::DeletionReason::TypeChange
                   ? " (копия " + column.originalName + " до смены типа)"
                   : " (было " + column.originalName + ")")
           << ", значений: " << column.count << '\n';
    if (item.fields.empty()) {
        output << "        подходящих полей нет\n";
        return;
    }
    for (const storage::FieldCandidate& field : item.fields) {
        output << "        " << field.field << ": "
               << (field.filled == 0 ? "пусто" : "заполнено " + std::to_string(field.filled))
               << '\n';
    }
    const storage::FieldCandidate& best = item.fields.front();
    output << "      перенести: "
           << moveCommand(name, {column.table, column.column, best.field, best.filled != 0})
           << '\n';
}

int deletedColumns(const std::string& name, InfobaseManager& manager, std::ostream& output) {
    const InfobaseStatus status = manager.check(name);
    printStatus(status, output);
    if (status.state != InfobaseState::Ready) {
        return 1;
    }
    const std::vector<storage::DeletedColumn> columns = manager.deletedColumns(name);
    if (columns.empty()) {
        output << name << ": удалённых колонок нет\n";
        return 0;
    }
    output << name << ": удалённые колонки\n";
    for (const storage::DeletedColumn& item : columns) {
        printCandidates(item, name, output);
    }
    return 0;
}

struct MoveOptions {
    bool overwrite = false;
    bool confirmed = false;
};

// Флаги move-column после четырёх аргументов, в любом порядке, каждый не больше раза.
// nullopt - аргументов не столько или флаг неизвестен.
std::optional<MoveOptions> moveOptions(const std::vector<std::string>& arguments) {
    if (arguments.size() < 5) {
        return std::nullopt;
    }
    MoveOptions options;
    for (std::size_t i = 5; i < arguments.size(); ++i) {
        bool& flag = arguments[i] == kOverwrite ? options.overwrite : options.confirmed;
        if ((arguments[i] != kOverwrite && arguments[i] != kAllowDataLoss) || flag) {
            return std::nullopt;
        }
        flag = true;
    }
    return options;
}

int moveColumn(const std::string& name, const storage::ColumnMove& move, DataLossPolicy policy,
               InfobaseManager& manager, std::ostream& output) {
    const InfobaseStatus status = manager.check(name);
    printStatus(status, output);
    if (status.state != InfobaseState::Ready) {
        return 1;
    }
    const storage::MoveCounts counts = manager.moveColumn(name, move, policy);
    const std::string column = move.table + "." + move.column;
    if (policy == DataLossPolicy::Allow) {
        output << name << ": перенесено значений: " << counts.asIs + counts.changed
               << ", изменено записей: " << counts.records << '\n'
               << "  Колонка " << column << " осталась, удалить: platform_server purge-deleted "
               << name << '\n';
        return 0;
    }
    output << name << ": перенос " << column << " → " << move.field << '\n'
           << "    перенесутся как есть: " << counts.asIs << '\n'
           << "    изменятся при переводе типа: " << counts.changed << '\n';
    if (move.overwrite) {
        output << "    из них перезапишут заполненное поле: " << counts.overwritten << '\n';
    }
    output << "    не переводятся, не переносятся: " << counts.notConverted << '\n'
           << (move.overwrite ? "    в поле то же значение, не трогается: "
                              : "    поле уже заполнено, не трогается: ")
           << counts.filled << '\n';
    if (!move.overwrite && counts.filled > 0) {
        output << "  Перезаписать заполненные: добавьте " << kOverwrite << '\n';
    }
    if (counts.asIs + counts.changed == 0) {
        output << "  Переносить нечего\n";
        return 0;
    }
    output << "  Записи сохранятся от имени Системы: вырастут версии, изменения попадут в журнал";
    if (counts.overwritten > 0) {
        output << ",\n  прежние значения полей останутся в истории записей";
    }
    output << ".\n  Подтвердите:\n    " << moveCommand(name, move) << ' ' << kAllowDataLoss << '\n';
    return 0;
}

int setPassword(const std::string& name, const std::string& login, InfobaseManager& manager,
                const RunEnvironment& environment, std::ostream& output, std::ostream& errors) {
    if (!environment.readPassword) {
        errors << "Пароль не прочитать\n";
        return 1;
    }
    const std::string password = environment.readPassword();
    const std::string user = manager.setPassword(name, login, password);
    output << name << ": пароль пользователя «" << user << "» задан\n";
    return 0;
}

int addDemoData(const std::string& name, InfobaseManager& manager, std::ostream& output) {
    const InfobaseStatus status = manager.check(name);
    printStatus(status, output);
    if (status.state != InfobaseState::Ready) {
        return 1;
    }
    const DemoDataReport report = manager.addDemoData(name);
    if (report.alreadyAdded) {
        output << name << ": демо-данные уже есть\n";
        return 0;
    }
    output << name << ": добавлены демо-данные, сохранений: " << report.commits << '\n';
    for (const std::string& line : report.created) {
        output << "    " << line << '\n';
    }
    return 0;
}

} // namespace

int runCommand(const std::vector<std::string>& arguments, InfobaseManager& manager,
               std::ostream& output, std::ostream& errors, const RunEnvironment& environment) {
    try {
        const std::string& command = arguments.empty() ? std::string() : arguments[0];
        if (arguments.empty() || (command == "help" && arguments.size() == 1)) {
            output << kHelp;
            return 0;
        }
        if (command == "list-infobases" && arguments.size() == 1) {
            return listInfobases(manager, output);
        }
        if (command == "run" &&
            (arguments.size() == 1 || (arguments.size() == 2 && arguments[1] == kForeground))) {
            return runServer(manager, environment, output, errors);
        }
        if (command == "status" && arguments.size() == 1) {
            return showStatus(manager, output);
        }
        if (command == "stop" && arguments.size() == 1) {
            return stopServer(false, manager, environment, output, errors);
        }
        if (command == "stop" && arguments.size() == 2 && arguments[1] == kForce) {
            return stopServer(true, manager, environment, output, errors);
        }
        if (command == "drop-infobase" && arguments.size() == 2) {
            return dropInfobase(arguments[1], DataLossPolicy::Ask, manager, output);
        }
        if (command == "drop-infobase" && arguments.size() == 3 && arguments[2] == kAllowDataLoss) {
            return dropInfobase(arguments[1], DataLossPolicy::Allow, manager, output);
        }
        if (command == "restore-infobase" && arguments.size() == 3) {
            return restoreInfobase(arguments[1], arguments[2], DataLossPolicy::Ask, manager,
                                   output);
        }
        if (command == "restore-infobase" && arguments.size() == 4 &&
            arguments[3] == kAllowDataLoss) {
            return restoreInfobase(arguments[1], arguments[2], DataLossPolicy::Allow, manager,
                                   output);
        }
        if (command == "backup-infobase" && arguments.size() == 3) {
            return backupInfobase(arguments[1], arguments[2], manager, output);
        }
        if (command == "update-infobase" && arguments.size() == 2 && arguments[1] == kAll) {
            return updateAll(manager, output);
        }
        if (command == "create-infobase" && arguments.size() == 2) {
            return createInfobase(arguments[1], kDefaultLocale, manager, output);
        }
        if (command == "create-infobase" && arguments.size() == 4 && arguments[2] == kLocale) {
            return createInfobase(arguments[1], arguments[3], manager, output);
        }
        if (command == "update-infobase" && arguments.size() == 2) {
            return updateInfobase(arguments[1], DataLossPolicy::Ask, manager, output);
        }
        if (command == "update-infobase" && arguments.size() == 3 &&
            arguments[2] == kAllowDataLoss) {
            return updateInfobase(arguments[1], DataLossPolicy::Allow, manager, output);
        }
        if (command == "purge-deleted" && arguments.size() == 2) {
            return purgeDeleted(arguments[1], DataLossPolicy::Ask, manager, output);
        }
        if (command == "purge-deleted" && arguments.size() == 3 && arguments[2] == kAllowDataLoss) {
            return purgeDeleted(arguments[1], DataLossPolicy::Allow, manager, output);
        }
        if (command == "deleted-columns" && arguments.size() == 2) {
            return deletedColumns(arguments[1], manager, output);
        }
        if (const std::optional<MoveOptions> options = moveOptions(arguments);
            command == "move-column" && options) {
            return moveColumn(
                arguments[1], {arguments[2], arguments[3], arguments[4], options->overwrite},
                options->confirmed ? DataLossPolicy::Allow : DataLossPolicy::Ask, manager, output);
        }
        if (command == "set-password" && arguments.size() == 3) {
            return setPassword(arguments[1], arguments[2], manager, environment, output, errors);
        }
        if (command == "add-demo-data" && arguments.size() == 2) {
            return addDemoData(arguments[1], manager, output);
        }
        errors << "Неверная команда\n" << kHelp;
    } catch (const std::exception& error) {
        errors << error.what() << '\n';
    }
    return 1;
}

int checkModules(const InstalledModules& installed, std::ostream& output) {
    output << "Каталог модулей: " << installed.catalog.folder.string() << '\n'
           << "Платформа " << kernel::version() << ", ключ сборки: " << PLATFORM_STORAGE_BUILD_KEY
           << '\n';
    for (const passport::ModuleReport& report : installed.catalog.modules) {
        if (report.problems.empty()) {
            output << report.name << ' ' << report.version << ": годен\n";
        }
    }
    if (installed.catalog.error.empty() && installed.catalog.modules.empty()) {
        output << "Модулей нет\n";
    }
    printModuleProblems(installed, output);
    const bool usable =
        installed.catalog.error.empty() &&
        std::all_of(installed.catalog.modules.begin(), installed.catalog.modules.end(),
                    [](const passport::ModuleReport& report) { return report.problems.empty(); });
    return usable ? 0 : 1;
}

int checkDelivery(const Delivery& delivery, std::ostream& output) {
    output << "Поставка: " << delivery.folder.string() << '\n';
    if (!delivery.problems.empty()) {
        output << "Испорчена:\n";
        printLines(delivery.problems, output);
        return 1;
    }
    if (delivery.version.empty()) {
        output << "Это не поставка, а пакет или сборка разработчика: файла SHA256SUMS здесь нет.\n"
                  "Клиентов сервер отсюда не раздаёт\n";
        return 1;
    }
    output << "Версия " << delivery.version << ", файлы целы\n";
    for (const DeliveredClient& client : delivery.clients) {
        std::uint64_t bytes = 0;
        for (const DeliveredFile& file : client.files) {
            bytes += file.size;
        }
        output << "Клиент " << client.target << ' ' << client.version
               << ": файлов: " << client.files.size() << ", " << sizeText(bytes) << '\n';
    }
    if (!delivery.warnings.empty()) {
        output << "Модули, которых не получат клиенты:\n";
        printLines(delivery.warnings, output);
        return 1;
    }
    return 0;
}

void printModuleProblems(const InstalledModules& installed, std::ostream& errors) {
    if (!installed.catalog.error.empty()) {
        errors << installed.catalog.error << '\n';
    }
    for (const passport::ModuleReport& report : installed.catalog.modules) {
        if (report.problems.empty()) {
            continue;
        }
        errors << report.name << (report.version.empty() ? "" : " ") << report.version
               << ": не загружен\n";
        for (const std::string& problem : report.problems) {
            errors << "    " << problem << '\n';
        }
    }
}

} // namespace platform::server
