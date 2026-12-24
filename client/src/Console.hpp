#pragma once

#include <platform/client/TaskQueue.hpp>
#include <platform/client/Workspace.hpp>

#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace platform::client {

struct ConsoleOptions {
    ServerAddress address;
    std::string infobase;
    std::string login;
    // Печатать "> " перед каждой командой: для человека за терминалом.
    bool prompt = false;
};

// Диалог с рабочим местом (D-086, D-096). Открытых записей может быть несколько, команды работают с
// текущей.
class Console {
public:
    // Подключается, выбирает базу и входит. Бросает ConnectionError или ServerError.
    Console(const ConsoleOptions& options, const std::string& password, std::ostream& output);

    // Выполняет одну строку и печатает ответ, в том числе отказ сервера. false - пора выходить.
    // Если связь потеряна, бросает ConnectionError: дальше работать не с чем.
    bool execute(const std::string& line);

private:
    using Arguments = std::vector<std::string>;

    void run(const Arguments& arguments);
    void create(const std::string& name);
    void open(const std::string& name, const std::string& id);
    void listOpened();
    void use(const std::string& number);
    void close(const Arguments& arguments);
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
    void print(const std::vector<protocol::ChangedRecord>& changes);
    void print(const std::vector<Difference>& differences);
    // Чего ждёт текущая запись после resolve и choose.
    void printNextStep();
    // Ключ и состояние записи одной строкой.
    std::string title(const RecordKey& key) const;
    // Текущая запись. Если её нет - ошибка команды.
    const RecordKey& current() const;
    // То же для команд, после которых несохранённое пропадает: они требуют слова yes.
    const RecordKey& confirmed(const Arguments& arguments) const;

    std::ostream& output_;
    TaskQueue queue_;
    // Уведомления, которые ещё не напечатаны.
    std::vector<protocol::ChangedRecord> heard_;
    // Почему нет связи. Пусто, пока она есть.
    std::string closed_;
    Workspace workspace_;
    std::optional<RecordKey> current_;
};

// platform_client connect: выполняет строки input, пока не встретит quit или конец ввода.
// Возвращает код выхода: 1, если не удалось войти или потеряна связь, причина - в errors.
int runConsole(const ConsoleOptions& options, std::string password, std::istream& input,
               std::ostream& output, std::ostream& errors);

} // namespace platform::client
