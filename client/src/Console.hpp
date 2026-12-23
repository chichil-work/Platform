#pragma once

#include <platform/client/ServerConnection.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Schema.hpp>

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

// Диалог с одной открытой записью (D-086): она живёт в памяти, поэтому её версия может отстать
// от базы, и тогда save получает конфликт.
class Console {
public:
    // Подключается, выбирает базу и входит. Бросает то же, что ServerConnection.
    Console(const ConsoleOptions& options, const std::string& password, std::ostream& output);

    // Выполняет одну строку и печатает ответ, в том числе отказ сервера. false - пора выходить.
    // Если связь потеряна, бросает ConnectionError или protocol::ProtocolError: дальше работать не
    // с чем.
    bool execute(const std::string& line);

private:
    using Arguments = std::vector<std::string>;

    void run(const Arguments& arguments);
    void create(const std::string& name);
    void open(const std::string& name, const std::string& id);
    void show();
    void set(const Arguments& arguments);
    void add(const Arguments& arguments);
    void remove(const std::string& part, const std::string& number);
    void save();
    void watch(const Arguments& arguments);
    void print(const std::vector<protocol::ChangedRecord>& changes);
    // Открытая запись. Если её нет - ошибка команды.
    kernel::Record& opened();

    kernel::Schema schema_;
    ServerConnection connection_;
    std::ostream& output_;
    std::optional<kernel::Record> record_;
};

// platform_client connect: выполняет строки input, пока не встретит quit или конец ввода.
// Возвращает код выхода: 1, если не удалось войти или потеряна связь, причина - в errors.
int runConsole(const ConsoleOptions& options, std::string password, std::istream& input,
               std::ostream& output, std::ostream& errors);

} // namespace platform::client
