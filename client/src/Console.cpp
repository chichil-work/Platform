#include "Console.hpp"

#include "ClientModules.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/ValueText.hpp>
#include <platform/protocol/RecordCodec.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace platform::client {

namespace {

constexpr const char* kHelp =
    "Команды:\n"
    "  new RECORD                    новая запись в памяти\n"
    "  open RECORD ID                прочитать запись с сервера\n"
    "  show                          показать открытую запись\n"
    "  set ПОЛЕ [ЗНАЧЕНИЕ]          изменить поле, без значения - очистить\n"
    "  add ЧАСТЬ ПОЛЕ=ЗНАЧЕНИЕ ...  добавить строку табличной части\n"
    "  remove ЧАСТЬ НОМЕР            удалить строку\n"
    "  mark, unmark                  поставить и снять пометку на удаление\n"
    "  save                          сохранить открытую запись\n"
    "  watch СЕКУНДЫ RECORD ...      ждать изменений других пользователей\n"
    "  help, quit                    эта справка, выход\n"
    "Значение с пробелами - в двойных кавычках: set title \"Болт М8\". Кавычка внутри - \\\".\n"
    "Подписка watch остаётся: следующий watch покажет и то, что пришло между ними.\n"
    "Сервер закрывает соединение через 60 минут без сообщений, и несохранённое пропадает. Срок\n"
    "продлевают только open, save и watch: остальные команды на сервер не ходят.\n";

// Реже срока сервера (60 минут): ожидание не должно его исчерпать.
constexpr std::chrono::seconds kPingInterval = std::chrono::minutes(1);
constexpr std::size_t kMaxWatchSeconds = 24 * 60 * 60;

// Команда набрана неверно.
class UsageError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Слова строки. В двойных кавычках пробелы - часть слова, "" - пустое слово. \" и \\ - кавычка и
// обратная черта.
std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> result;
    std::string word;
    bool started = false;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char symbol = line[i];
        if (symbol == '\\' && i + 1 < line.size() && (line[i + 1] == '"' || line[i + 1] == '\\')) {
            word += line[++i];
            started = true;
        } else if (symbol == '"') {
            quoted = !quoted;
            started = true;
        } else if (!quoted && (symbol == ' ' || symbol == '\t' || symbol == '\r')) {
            if (started) {
                result.push_back(word);
                word.clear();
                started = false;
            }
        } else {
            word += symbol;
            started = true;
        }
    }
    if (quoted) {
        throw UsageError("Не закрыта кавычка");
    }
    if (started) {
        result.push_back(word);
    }
    return result;
}

void requireArguments(const std::vector<std::string>& arguments, std::size_t count,
                      const char* usage) {
    if (arguments.size() != count) {
        throw UsageError(std::string("Формат команды: ") + usage);
    }
}

// Целое от 1 до maximum.
std::size_t parseNumber(const std::string& text, std::size_t maximum) {
    std::size_t number = 0;
    const char* end = text.data() + text.size();
    const auto [parsed, error] = std::from_chars(text.data(), end, number);
    if (error != std::errc() || parsed != end || number == 0 || number > maximum) {
        throw UsageError("Нужно число от 1 до " + std::to_string(maximum));
    }
    return number;
}

// Значение поля name из fields, набранное текстом. nullopt - пустое.
kernel::Value fieldValue(const kernel::FieldSet& fields, const std::string& name,
                         const std::optional<std::string>& text) {
    const kernel::FieldDescriptor* field = fields.find(name);
    if (field == nullptr) {
        throw UsageError("Нет поля " + name);
    }
    return kernel::parseValueText(text, field->type);
}

// Модуль platform и общие части модулей, с которыми собран клиент. Отпечаток такой схемы должен
// совпасть с серверным.
kernel::Schema clientSchema() {
    static const kernel::PlatformModule platformModule{};
    std::vector<const kernel::Module*> modules = {&platformModule};
    for (const kernel::Module* module : clientModules()) {
        modules.push_back(module);
    }
    std::vector<kernel::ModuleDescriptor> descriptors;
    descriptors.reserve(modules.size());
    for (const kernel::Module* module : modules) {
        descriptors.push_back(module->descriptor());
    }
    std::vector<const kernel::Module*> ordered;
    ordered.reserve(modules.size());
    for (const std::size_t index : kernel::dependencyOrder(descriptors)) {
        ordered.push_back(modules[index]);
    }
    return kernel::buildSchema(ordered);
}

} // namespace

Console::Console(const ConsoleOptions& options, const std::string& password, std::ostream& output)
    : schema_(clientSchema()), connection_(options.address), output_(output) {
    connection_.openInfobase(options.infobase, schema_);
    const User user = connection_.login(options.login, password);
    output_ << "База " << options.infobase << ", вы вошли как " << user.name
            << ". help - список команд\n";
    output_.flush();
}

bool Console::execute(const std::string& line) {
    try {
        const Arguments arguments = words(line);
        if (arguments.size() == 1 && arguments[0] == "quit") {
            return false;
        }
        if (!arguments.empty()) {
            run(arguments);
        }
    } catch (const UsageError& error) {
        output_ << error.what() << '\n';
    } catch (const ServerError& error) {
        output_ << error.what() << '\n';
    } catch (const kernel::KernelError& error) {
        output_ << error.what() << '\n';
    }
    output_.flush();
    return true;
}

void Console::run(const Arguments& arguments) {
    const std::string& command = arguments[0];
    if (command == "help") {
        requireArguments(arguments, 1, "help");
        output_ << kHelp << "Record:";
        for (const auto& record : schema_.records()) {
            output_ << ' ' << record->name;
        }
        output_ << '\n';
    } else if (command == "new") {
        requireArguments(arguments, 2, "new RECORD");
        create(arguments[1]);
    } else if (command == "open") {
        requireArguments(arguments, 3, "open RECORD ID");
        open(arguments[1], arguments[2]);
    } else if (command == "show") {
        requireArguments(arguments, 1, "show");
        show();
    } else if (command == "set") {
        set(arguments);
    } else if (command == "add") {
        add(arguments);
    } else if (command == "remove") {
        requireArguments(arguments, 3, "remove ЧАСТЬ НОМЕР");
        remove(arguments[1], arguments[2]);
    } else if (command == "mark" || command == "unmark") {
        requireArguments(arguments, 1, "mark или unmark");
        opened().setDeleted(command == "mark");
    } else if (command == "save") {
        requireArguments(arguments, 1, "save");
        save();
    } else if (command == "watch") {
        watch(arguments);
    } else {
        throw UsageError("Неизвестная команда, список команд - help");
    }
}

void Console::create(const std::string& name) {
    record_ = kernel::Record::create(schema_.get(name));
    output_ << "Новая запись " << name << ' ' << record_->id().toString() << '\n';
}

void Console::open(const std::string& name, const std::string& id) {
    const auto descriptor = schema_.get(name);
    const std::optional<kernel::Uuid> uuid = kernel::Uuid::parse(id);
    if (!uuid) {
        throw UsageError("Неверный id: " + id);
    }
    const std::vector<protocol::FetchResult> results = connection_.fetch({{name, *uuid}});
    const protocol::FetchResult& result = results.at(0);
    if (result.status != protocol::FetchStatus::Changed) {
        // Прежняя открытая запись остаётся.
        output_ << "Не открыто: записи нет\n";
        return;
    }
    record_ = kernel::Record::fromSnapshot(descriptor, result.snapshot.value());
    show();
}

void Console::show() {
    const kernel::Record& record = opened();
    const kernel::RecordDescriptor& descriptor = record.descriptor();
    output_ << descriptor.name << ' ' << record.id().toString();
    if (record.isNew()) {
        output_ << ", новая, ещё не сохранена";
    } else {
        output_ << ", версия " << record.version();
        if (record.isModified()) {
            output_ << ", есть несохранённые изменения";
        }
    }
    if (record.isDeleted()) {
        output_ << ", помечена на удаление";
    }
    output_ << '\n';
    for (const kernel::FieldDescriptor& field : descriptor.fields.all()) {
        output_ << "  " << field.name << " = "
                << kernel::valueText(record.get(field.name)).value_or("") << '\n';
    }
    for (const kernel::TablePartDescriptor& part : descriptor.tableParts) {
        output_ << "  " << part.name << ":\n";
        std::size_t number = 0;
        for (const kernel::Row& row : record.tablePart(part.name).rows()) {
            output_ << "    " << ++number << '.';
            for (const kernel::FieldDescriptor& field : part.fields.all()) {
                output_ << "  " << field.name << '='
                        << kernel::valueText(row.get(field.name)).value_or("");
            }
            output_ << '\n';
        }
    }
}

void Console::set(const Arguments& arguments) {
    if (arguments.size() != 2 && arguments.size() != 3) {
        throw UsageError("Формат команды: set ПОЛЕ [ЗНАЧЕНИЕ], значение с пробелами - в двойных "
                         "кавычках");
    }
    kernel::Record& record = opened();
    const std::string& name = arguments[1];
    std::optional<std::string> text;
    if (arguments.size() == 3) {
        text = arguments[2];
    }
    record.set(name, fieldValue(record.descriptor().fields, name, text));
}

void Console::add(const Arguments& arguments) {
    if (arguments.size() < 3) {
        throw UsageError("Формат команды: add ЧАСТЬ ПОЛЕ=ЗНАЧЕНИЕ ...");
    }
    // Строку добавляют в копию: ошибка в любом поле оставляет запись прежней.
    kernel::Record updated = opened();
    kernel::TablePart& part = updated.tablePart(arguments[1]);
    const kernel::FieldSet& fields = updated.descriptor().findTablePart(arguments[1])->fields;
    kernel::Row& row = part.addRow();
    for (std::size_t i = 2; i < arguments.size(); ++i) {
        const std::size_t equals = arguments[i].find('=');
        if (equals == std::string::npos) {
            throw UsageError("Нужно ПОЛЕ=ЗНАЧЕНИЕ: " + arguments[i]);
        }
        const std::string name = arguments[i].substr(0, equals);
        std::optional<std::string> text;
        if (equals + 1 < arguments[i].size()) {
            text = arguments[i].substr(equals + 1);
        }
        row.set(name, fieldValue(fields, name, text));
    }
    const std::size_t number = part.size();
    record_ = std::move(updated);
    output_ << "Добавлена строка " << number << '\n';
}

void Console::remove(const std::string& part, const std::string& number) {
    kernel::TablePart& rows = opened().tablePart(part);
    if (rows.size() == 0) {
        throw UsageError("В части " + part + " нет строк");
    }
    const std::size_t index = parseNumber(number, rows.size()) - 1;
    // Копия: removeRow меняет вектор, внутри которого лежит id.
    const kernel::Uuid id = rows.rows()[index].id();
    rows.removeRow(id);
}

void Console::save() {
    kernel::Record& record = opened();
    try {
        const std::vector<protocol::SavedRecord> saved =
            connection_.commit({kernel::Uuid::generateV7(), {record.collectChanges()}});
        if (const std::optional<kernel::SaveStamp>& stamp = saved.at(0).stamp) {
            record.acceptChanges(*stamp);
            output_ << "Сохранено, версия " << record.version() << '\n';
        } else {
            output_ << "Изменений нет, версия " << record.version() << '\n';
        }
    } catch (const CommitConflict& conflict) {
        if (conflict.actual() == 0) {
            output_ << "Не сохранено: записи в базе нет\n";
        } else {
            output_ << "Не сохранено: запись изменил другой пользователь, у вас версия "
                    << conflict.expected() << ", в базе " << conflict.actual()
                    << ". Откройте её заново\n";
        }
    } catch (const CommitInvalid& invalid) {
        output_ << "Не сохранено:\n";
        for (const kernel::ValidationError& error : invalid.errors()) {
            output_ << "  " << error.path << ": " << error.message << '\n';
        }
    } catch (const ServerError& error) {
        output_ << "Не сохранено: " << error.what() << '\n';
    } catch (const ConnectionError&) {
        throw ConnectionError("Нет связи: неизвестно, сохранена ли запись. Откройте её заново");
    } catch (const protocol::ProtocolError&) {
        throw ConnectionError("Нет связи: неизвестно, сохранена ли запись. Откройте её заново");
    }
}

void Console::watch(const Arguments& arguments) {
    if (arguments.size() < 3) {
        throw UsageError("Формат команды: watch СЕКУНДЫ RECORD ...");
    }
    const std::size_t seconds = parseNumber(arguments[1], kMaxWatchSeconds);
    connection_.subscribe({arguments.begin() + 2, arguments.end()});
    output_ << "Жду изменений " << seconds << " с\n";
    output_.flush();

    using Clock = std::chrono::steady_clock;
    const auto end =
        Clock::now() + std::chrono::seconds(static_cast<std::chrono::seconds::rep>(seconds));
    auto nextPing = Clock::now() + kPingInterval;
    for (auto now = Clock::now(); now < end; now = Clock::now()) {
        if (now >= nextPing) {
            connection_.ping();
            nextPing = now + kPingInterval;
        }
        const auto left =
            std::chrono::ceil<std::chrono::milliseconds>(std::min(end, nextPing) - now);
        print(connection_.waitForChanges(left));
    }
    output_ << "Ожидание закончено\n";
}

void Console::print(const std::vector<protocol::ChangedRecord>& changes) {
    for (const protocol::ChangedRecord& change : changes) {
        output_ << "Изменена " << change.record << ' ' << change.id.toString() << ": версия "
                << change.version << '\n';
    }
    // Уведомление видно сразу, а не после конца ожидания.
    output_.flush();
}

kernel::Record& Console::opened() {
    if (!record_) {
        throw UsageError("Нет открытой записи: new RECORD или open RECORD ID");
    }
    return *record_;
}

int runConsole(const ConsoleOptions& options, std::string password, std::istream& input,
               std::ostream& output, std::ostream& errors) {
    try {
        Console console(options, password, output);
        for (;;) {
            if (options.prompt) {
                output << "> " << std::flush;
            }
            std::string line;
            if (!std::getline(input, line) || !console.execute(line)) {
                return 0;
            }
        }
    } catch (const std::exception& error) {
        errors << error.what() << '\n';
        return 1;
    }
}

} // namespace platform::client
