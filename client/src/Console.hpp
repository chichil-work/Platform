#pragma once

#include "CatalogPages.hpp"
#include <platform/client/TaskQueue.hpp>
#include <platform/client/Workspace.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/protocol/Protocol.hpp>

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace platform::client {

struct ConsoleOptions {
    ServerAddress address;
    std::string infobase;
    std::string login;
    // Печатать "> " перед каждой командой: для человека за терминалом.
    bool prompt = false;
    // Каталог черновиков. Пусто - несохранённое при выходе пропадает.
    std::filesystem::path drafts = {};
    // Обычно schemaFrom: из каких модулей база, скажет сервер (D-116).
    SchemaOf schemaOf = {};
};

// Этот клиент серверу больше не подходит, работу продолжит только запущенный заново.
class RestartNeeded : public ConnectionError {
public:
    using ConnectionError::ConnectionError;
};

// Диалог с рабочим местом (D-086, D-096). Открытых записей может быть несколько, команды работают с
// текущей.
class Console {
public:
    // Подключается, выбирает базу и входит. Бросает ConnectionError или ServerError.
    Console(const ConsoleOptions& options, const std::string& password, std::ostream& output);

    // Печатает приглашение и читает строку. Пока её набирают, рабочее место продолжает работать:
    // восстанавливает связь и обновляет записи. nullopt - конец ввода. Бросает как execute.
    std::optional<std::string> readLine(std::istream& input);
    // Выполняет одну строку и печатает ответ, в том числе отказ сервера. false - пора выходить.
    // Связи нет - ждёт, пока она восстановится. ConnectionError, если рабочее место больше не
    // подключается: пароль не подошёл. RestartNeeded, если сервер тем временем обновили.
    bool execute(const std::string& line);

private:
    using Arguments = std::vector<std::string>;

    // То, что нужно вывести между командами: приглашение после этого печатается ещё раз.
    void notice(const std::string& text);
    void noticeUpdate(const RecordKey& key, RecordUpdate update);
    void noticeForm(const RecordKey& key, FormUpdate update);
    void noticeLists();
    // Что вернулось из черновиков прошлого запуска. Последняя такая запись становится текущей.
    void printRecovered();
    // Выполняет задачи очереди, пока done не вернёт true. ConnectionError, если рабочее место
    // больше не подключается.
    void runUntil(const std::function<bool()>& done);
    // Рабочее место больше не подключается - ConnectionError или RestartNeeded.
    void requireAccepted() const;
    // Как waitReply, но через runUntil: обрыв связи ожидание не прерывает.
    template <typename T, typename Request> T wait(const Request& request);

    void run(const Arguments& arguments);
    void create(const std::string& record);
    void open(const Arguments& arguments);
    void open(const RecordKey& key);
    // Следующая часть истории по запросу history_.
    void showHistoryPart();
    void revert(const Arguments& arguments);
    // По чему узнают записи, на которые ведут ссылки (D-135).
    Presentations presentations(const std::set<RecordKey>& records);
    void list(const Arguments& arguments);
    // Каталог картотек (D-133). text - что искать, пусто - показать все.
    void showCatalog(const std::string& text);
    // Record по имени или по номеру из показанного каталога.
    std::string chosenRecord(const std::string& text) const;
    // Следующая часть того, что показано последним: списка, каталога или истории.
    void more();
    // Показывает часть списка по запросу. fresh - это новый список, прежний больше не нужен.
    void showListPart(kernel::ListQuery query, bool fresh);
    void listOpened();
    void use(const std::string& number);
    void close(const Arguments& arguments);
    void closeList(const std::string& record);
    // close all, close records и close lists, except:RECORD,RECORD - какие оставить.
    void closeMany(const Arguments& arguments);
    // Показанный список закрыт: номера его строк и more больше не действуют.
    void forgetShown(const std::string& record);
    void postpone(const Arguments& arguments);
    void listPostponed();
    void resume(const std::string& number);
    void drop(const Arguments& arguments);
    void show();
    void set(const Arguments& arguments);
    void add(const Arguments& arguments);
    void remove(const std::string& part, const std::string& number);
    void mark(bool deleted);
    void save();
    void reload(const Arguments& arguments);
    void resolve(ConflictAction action);
    void choose(const std::string& number, Choice choice);
    void watch(const Arguments& arguments);
    void showTraffic();
    void print(const std::vector<protocol::ChangedRecord>& changes);
    // Правки, о которых нужно решить, и чего теперь ждёт запись.
    void printDifferences(std::vector<Difference> differences);
    void print(const std::vector<Difference>& differences, const Presentations& names);
    void printConflict(const RecordKey& key);
    // Текущую запись закрыли: выбирает другую.
    void leaveCurrent();
    // Чего ждёт текущая запись после resolve и choose.
    void printNextStep();
    // Всё, что показывает opened: открытое здесь, за ним - ещё не загруженное.
    std::vector<RecordKey> listed() const;
    // Ключ и состояние записи одной строкой. listedTitle - и для той, что здесь не загружена.
    std::string title(const RecordKey& key) const;
    std::string listedTitle(const RecordKey& key) const;
    // Отложенное этой записи. nullptr - его нет.
    const protocol::Postponed* postponedOf(const RecordKey& key) const;
    // Отложенное по номеру из последнего показанного списка.
    const kernel::Uuid& numbered(const std::string& number) const;
    // Текущая запись. Если её нет - ошибка команды.
    const RecordKey& current() const;
    // То же для команд, после которых несохранённое пропадает: они требуют слова yes.
    const RecordKey& confirmed(const Arguments& arguments) const;

    std::ostream& output_;
    const bool prompt_;
    // На экране приглашение, пользователь набирает команду.
    bool reading_ = false;
    TaskQueue queue_;
    // Уведомления, которые ещё не напечатаны.
    std::vector<protocol::ChangedRecord> heard_;
    // Почему нет связи. nullopt, пока она есть.
    std::optional<std::string> lost_;
    // Почему рабочее место больше не подключается.
    std::optional<std::string> refused_;
    // Поможет запустить клиента заново: сервер или модули базы обновили.
    bool restart_ = false;
    Workspace workspace_;
    std::optional<RecordKey> current_;
    // Что показала последняя команда postponed. Список мог с тех пор измениться, а номер всё равно
    // попадёт в ту запись, которую видел пользователь.
    std::vector<kernel::Uuid> numbered_;
    // Последний показанный список: запрос следующей части и записи всех показанных строк.
    std::optional<kernel::ListQuery> list_;
    std::vector<RecordKey> rows_;
    CatalogPages catalog_;
    // Запрос следующей части истории. nullopt - показана вся.
    std::optional<protocol::HistoryQuery> history_;
    // Что показано последним: это продолжает more.
    enum class Shown { List, Catalog, History };
    Shown shown_ = Shown::List;
    // Что уже показала команда traffic.
    Traffic shownTraffic_;
};

// platform_client connect: выполняет строки input, пока не встретит quit или конец ввода.
// Возвращает код выхода: 1, если не удалось войти или подключиться заново нельзя, причина - в
// errors. Если поможет клиент другой версии, человеку за терминалом (options.prompt) -
// kRestartCode. Скрипту всегда 1: следующую его команду новый клиент принял бы за пароль.
int runConsole(const ConsoleOptions& options, std::string password, std::istream& input,
               std::ostream& output, std::ostream& errors);

} // namespace platform::client
