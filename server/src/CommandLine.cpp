#include "CommandLine.hpp"

#include <cstddef>
#include <exception>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace platform::server {

namespace {

constexpr const char* kAllowDataLoss = "--allow-data-loss";
constexpr const char* kOverwrite = "--overwrite";

constexpr const char* kHelp =
    "Использование:\n"
    "  platform_server                         запустить сервер\n"
    "  platform_server create-infobase ИМЯ     создать информационную базу\n"
    "  platform_server list-infobases          показать информационные базы\n"
    "  platform_server update-infobase ИМЯ     реорганизовать таблицы базы\n"
    "      --allow-data-loss                   разрешить изменение значений, о котором\n"
    "                                          предупредил сервер\n"
    "  platform_server purge-deleted ИМЯ       показать удалённые колонки и таблицы\n"
    "      --allow-data-loss                   удалить их окончательно\n"
    "  platform_server deleted-columns ИМЯ     показать удалённые колонки и поля для переноса\n"
    "  platform_server move-column ИМЯ ТАБЛИЦА КОЛОНКА ПОЛЕ\n"
    "                                          показать, что перенесётся из колонки в поле\n"
    "      --overwrite                         и в заполненные поля, где значение другое\n"
    "      --allow-data-loss                   перенести\n"
    "  platform_server add-demo-data ИМЯ       добавить демо-данные модулей\n"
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

void printStatus(const InfobaseStatus& status, std::ostream& output) {
    const std::string& name = status.infobase.name;
    switch (status.state) {
    case InfobaseState::Ready:
        output << name << ": готова\n";
        for (const std::string& action : status.report.actions) {
            output << "    " << action << '\n';
        }
        if (!status.report.losses.empty()) {
            output << "  Изменены значения:\n";
            printLosses(status, output);
        }
        return;
    case InfobaseState::NeedsConfirmation:
        output << name << ": закрыта, реорганизация изменит значения\n";
        printLosses(status, output);
        output << "  База пока не изменена. Прежние значения сохранятся в удалённых колонках.\n"
               << "  Сделайте резервную копию и подтвердите:\n"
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
    const InfobaseStatus status = manager.update(name, DataLossPolicy::Ask);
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
    const InfobaseStatus status = manager.update(name, DataLossPolicy::Ask);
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

int addDemoData(const std::string& name, InfobaseManager& manager, std::ostream& output) {
    const InfobaseStatus status = manager.update(name, DataLossPolicy::Ask);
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
        if (command == "add-demo-data" && arguments.size() == 2) {
            return addDemoData(arguments[1], manager, output);
        }
        errors << "Неверная команда\n" << kHelp;
    } catch (const std::exception& error) {
        errors << error.what() << '\n';
    }
    return 1;
}

} // namespace platform::server
