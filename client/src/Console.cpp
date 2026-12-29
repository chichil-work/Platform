#include "Console.hpp"

#include "ConsoleInput.hpp"
#include "RecordText.hpp"
#include "RestartCode.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/ValueText.hpp>
#include <platform/protocol/Protocol.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <istream>
#include <map>
#include <memory>
#include <ostream>
#include <thread>
#include <utility>

namespace platform::client {

namespace {

constexpr const char* kHelp =
    "Команды:\n"
    "  list                          каталог: какие картотеки есть в базе\n"
    "  list ~ТЕКСТ                   найти картотеку по названию, разделу или имени\n"
    "  list RECORD [УСЛОВИЕ ...]     список записей, созданные последними - первыми\n"
    "  more                          следующая часть списка, каталога или истории\n"
    "  open НОМЕР, open RECORD ID    открыть запись из списка или по id\n"
    "  new RECORD                    новая запись в памяти\n"
    "  opened                        открытые записи, текущая отмечена звёздочкой\n"
    "  use НОМЕР                     сделать текущей другую открытую запись\n"
    "  close [yes]                   закрыть запись, yes - вместе с несохранённым\n"
    "  close RECORD                  закрыть список\n"
    "  close records                 закрыть все записи, кроме несохранённых\n"
    "  close lists                   закрыть все списки\n"
    "  close all                     закрыть и записи, и списки\n"
    "RECORD - имя картотеки, оно видно в каталоге. Для list и new годится и номер оттуда.\n"
    "У последних трёх except:RECORD,RECORD - что оставить открытым.\n"
    "Открытые записи и списки - одни на всех устройствах, где вы вошли, несохранённое - у каждого "
    "своё.\n"
    "Условия списка: ПОЛЕ=ЗНАЧЕНИЕ, также != > < и ~ (содержит), ПОЛЕ= - пусто, ПОЛЕ!= - не "
    "пусто.\n"
    "Ещё у списка: sort:ПОЛЕ, sort:-ПОЛЕ - по убыванию, fields:ПОЛЕ,ПОЛЕ - что показать,\n"
    "rows:ЧИСЛО - строк в части, deleted - и помеченные на удаление.\n"
    "Команды для текущей записи:\n"
    "  show                          показать\n"
    "  set ПОЛЕ [ЗНАЧЕНИЕ]           изменить поле, без значения - очистить\n"
    "  add ЧАСТЬ ПОЛЕ=ЗНАЧЕНИЕ ...   добавить строку табличной части\n"
    "  remove ЧАСТЬ НОМЕР            удалить строку\n"
    "  mark, unmark                  поставить и снять пометку на удаление\n"
    "  save                          сохранить\n"
    "  history                       кто, когда и что изменил\n"
    "  revert ВЕРСИЯ [yes]           сделать запись такой, как в этой версии, и показать;\n"
    "                                сохраняет её save, yes - без моих изменений\n"
    "Если запись тем временем изменили, save её не сохраняет. Тогда:\n"
    "  carry                         перенести мои изменения на новую версию\n"
    "  compare                       сравнить с новой версией и решить о каждом изменении\n"
    "  mine НОМЕР, theirs НОМЕР      оставить моё или то, что на сервере\n"
    "  reload [yes]                  взять новую версию, yes - без моих изменений\n"
    "Отложенное видите только вы, на любом устройстве:\n"
    "  postpone [replace]            отложить правки и закрыть запись, replace - вместо прежних\n"
    "  postponed                     список отложенного\n"
    "  resume НОМЕР                  открыть отложенное и продолжить, save его уберёт\n"
    "  drop НОМЕР yes                удалить отложенное\n"
    "Остальное:\n"
    "  watch СЕКУНДЫ RECORD ...      ждать изменений других пользователей\n"
    "  traffic                       сколько байт отправлено и принято\n"
    "  help, quit                    эта справка, выход\n"
    "Значение с пробелами - в двойных кавычках: set title \"Болт М8\". Кавычка внутри - \\\".\n"
    "Подписка watch остаётся: следующий watch покажет и то, что пришло между ними.\n"
    "После обрыва связи клиент подключается сам, несохранённое остаётся.\n"
    "Несохранённое остаётся и после выхода: его откроет следующий вход с этого компьютера.\n"
    "Не нужно - close yes или reload yes.\n";

constexpr const char* kConflictActions =
    "Дальше: carry - перенести мои изменения, compare - сравнить, reload - открыть заново\n";

constexpr const char* kNoList = "Сначала откройте картотеку. Какие есть - list";

// Сохранений в одной части истории.
constexpr std::size_t kHistoryItems = 10;

constexpr std::size_t kMaxWatchSeconds = 24 * 60 * 60;

std::string shownValue(const kernel::Value& value) {
    return kernel::valueText(value).value_or("пусто");
}

// Строка списка: ссылка видна как представление записи, если оно есть.
std::string describe(const kernel::ListRow& row, const std::vector<std::string>& fields) {
    std::string text;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const kernel::ListCell& cell = row.cells.at(i);
        const kernel::Value& shown =
            kernel::isNull(cell.presentation) ? cell.value : cell.presentation;
        text += fields[i] + '=' + kernel::valueText(shown).value_or("") + "  ";
    }
    text += std::string(kernel::kCreatedAt) + '=' + shownValue(row.createdAt) + "  " +
            kernel::kRecordId + '=' + row.id.toString();
    return row.deleted ? text + ", помечена на удаление" : text;
}

std::string joined(const std::vector<std::string>& names) {
    std::string text;
    for (const std::string& name : names) {
        text += (text.empty() ? "" : ", ") + name;
    }
    return text;
}

} // namespace

Console::Console(const ConsoleOptions& options, const std::string& password, std::ostream& output)
    : output_(output), prompt_(options.prompt),
      workspace_(
          options.address, options.infobase, options.schemaOf, options.drafts, queue_.executor(),
          {.changed =
               [this](const std::vector<protocol::ChangedRecord>& changes) {
                   heard_.insert(heard_.end(), changes.begin(), changes.end());
               },
           .updated = [this](const RecordKey& key,
                             RecordUpdate update) { noticeUpdate(key, update); },
           .formUpdated = [this](const RecordKey& key,
                                 FormUpdate update) { noticeForm(key, update); },
           .formsLimited =
               [this](std::size_t count) {
                   notice("Открытого больше " + std::to_string(protocol::kMaxOpenForms) +
                          ": только на этом устройстве записей и списков - " +
                          std::to_string(count) + ". Лишнее закрывает close");
               },
           .listsChanged = [this] { noticeLists(); },
           .postponedChanged =
               [this] { notice("Отложенное изменилось на другом устройстве. Список - postponed"); },
           .lost =
               [this](const std::string& reason) {
                   // Причина повторяется при каждой попытке, хватит одного раза.
                   if (lost_ != reason) {
                       lost_ = reason;
                       notice(reason + ". Подключаюсь снова");
                   }
               },
           .restored =
               [this] {
                   lost_.reset();
                   notice("Связь восстановлена");
               },
           .refused =
               [this](const ServerError& error) {
                   restart_ = error.code() == protocol::ErrorCode::VersionMismatch ||
                              error.code() == protocol::ErrorCode::SchemaMismatch;
                   refused_ = error.what();
                   if (error.code() == protocol::ErrorCode::VersionMismatch) {
                       refused_ = "Сервер обновили. " + *refused_;
                   }
                   if (reading_) {
                       notice(*refused_ + (restart_ ? ". Нажмите Enter, чтобы продолжить"
                                                    : ". Нажмите Enter, чтобы выйти"));
                   }
               },
           .draftsFailed =
               [this](const std::string& reason) {
                   notice("Несохранённое не записывается на диск и при выходе пропадёт. " + reason);
               }}) {
    const User user =
        wait<User>([&](const auto& done) { workspace_.login(options.login, password, done); });
    output_ << "База " << options.infobase << ", вы вошли как " << user.name
            << ". Картотеки - list, список команд - help\n";
    printRecovered();
    // Начинать не с чего: показать, что есть в базе.
    if (!current_ && workspace_.elsewhere().empty() && workspace_.lists().empty()) {
        execute("list");
    }
    output_.flush();
}

std::optional<std::string> Console::readLine(std::istream& input) {
    if (prompt_) {
        output_ << "> " << std::flush;
    }
    std::optional<std::string> line;
    bool ready = false;
    reading_ = prompt_;
    {
        // Чтение прервать нельзя, поэтому поток живёт ровно одну строку.
        const std::jthread reader([this, &input, &line, &ready] {
            std::string text;
            if (std::getline(input, text)) {
                line = std::move(text);
            }
            queue_.post([&ready] { ready = true; });
        });
        while (!queue_.runUntil([&ready] { return ready; }, std::chrono::hours(1))) {
        }
    }
    reading_ = false;
    return line;
}

bool Console::execute(const std::string& line) {
    try {
        const Arguments arguments = words(line);
        if (arguments.size() == 1 && arguments[0] == "quit") {
            return false;
        }
        // Всё, что пришло после прошлой команды.
        queue_.runUntil([] { return false; }, std::chrono::milliseconds(0));
        runUntil([&] { return arguments.empty() || !lost_; });
        if (!arguments.empty()) {
            run(arguments);
            // Следующей командой может быть quit, а сервер ещё не знает, что открыто и закрыто.
            runUntil([this] { return !workspace_.isSharing(); });
            // Предупреждение о пределе форм - в ответе на ту же команду.
            queue_.runUntil([] { return false; }, std::chrono::milliseconds(0));
        }
    } catch (const UsageError& error) {
        output_ << error.what() << '\n';
    } catch (const WorkspaceError& error) {
        output_ << error.what() << '\n';
    } catch (const ServerError& error) {
        output_ << error.what() << '\n';
    } catch (const kernel::KernelError& error) {
        output_ << error.what() << '\n';
    } catch (const protocol::ProtocolError& error) {
        // Запрос слишком большой и не отправлен.
        output_ << error.what() << '\n';
    }
    output_.flush();
    return true;
}

void Console::notice(const std::string& text) {
    if (reading_) {
        output_ << '\n';
    }
    output_ << text << '\n';
    if (reading_) {
        output_ << "> ";
    }
    output_.flush();
}

void Console::noticeUpdate(const RecordKey& key, RecordUpdate update) {
    switch (update) {
    case RecordUpdate::Refreshed:
        notice("Обновлено с сервера: " + title(key));
        break;
    case RecordUpdate::Outdated:
        notice("Запись изменили на сервере, ваши изменения на месте: " + title(key));
        break;
    case RecordUpdate::Missing:
        notice("Записи больше нет в базе: " + title(key));
        break;
    }
}

void Console::noticeForm(const RecordKey& key, FormUpdate update) {
    const std::string name = key.record + ' ' + key.id.toString();
    switch (update) {
    case FormUpdate::Opened:
        notice("Открыта на другом устройстве: " + name);
        break;
    case FormUpdate::Closed:
        notice("Закрыта на другом устройстве: " + name);
        break;
    case FormUpdate::Kept:
        notice("Закрыта на другом устройстве, здесь остаётся открытой: " + name);
        return;
    }
    if (current_ == key) {
        // Сама другую не выбирает: следующая команда изменила бы не ту запись.
        current_.reset();
        notice("Текущей записи нет, выберите её: opened, затем use НОМЕР");
    }
}

void Console::noticeLists() {
    const std::vector<std::string>& lists = workspace_.lists();
    notice("Открытые списки изменились на другом устройстве: " +
           (lists.empty() ? "их нет" : joined(lists)));
}

void Console::printRecovered() {
    const RecoveredDrafts& recovered = workspace_.recovered();
    for (const std::string& problem : recovered.problems) {
        output_ << problem << '\n';
    }
    for (const RecordKey& key : recovered.saved) {
        output_ << "Сохранено в конце прошлого запуска: " << title(key) << '\n';
        current_ = key;
    }
    for (const RecordKey& key : recovered.edited) {
        output_ << "Осталось с прошлого запуска: " << title(key) << '\n';
        current_ = key;
    }
    if (current_) {
        output_ << "Текущая запись: " << current_->record << ' ' << current_->id.toString()
                << ". Все открытые - opened\n";
    }
    const std::size_t others = workspace_.elsewhere().size();
    if (others > 0) {
        output_ << "Открыто в прошлый раз или на другом устройстве: " << others
                << ". Список - opened\n";
    }
    if (!workspace_.lists().empty()) {
        output_ << "Открытые списки: " << joined(workspace_.lists())
                << ". Показать - list RECORD\n";
    }
    if (!workspace_.postponed().empty()) {
        output_ << "Отложено: " << workspace_.postponed().size() << ". Список - postponed\n";
    }
}

void Console::runUntil(const std::function<bool()>& done) {
    while (!queue_.runUntil([&] { return refused_ || done(); }, std::chrono::hours(1))) {
    }
    requireAccepted();
}

void Console::requireAccepted() const {
    if (refused_ && restart_) {
        throw RestartNeeded(*refused_);
    }
    if (refused_) {
        throw ConnectionError(*refused_);
    }
}

template <typename T, typename Request> T Console::wait(const Request& request) {
    const auto answer = std::make_shared<std::unique_ptr<Result<T>>>();
    request(Callback<T>(
        [answer](Result<T> result) { *answer = std::make_unique<Result<T>>(std::move(result)); }));
    runUntil([&answer] { return *answer != nullptr; });
    return (*answer)->get();
}

void Console::run(const Arguments& arguments) {
    const std::string& command = arguments[0];
    if (command == "help") {
        requireArguments(arguments, 1, "help");
        output_ << kHelp;
    } else if (command == "new") {
        requireArguments(arguments, 2, "new RECORD или new НОМЕР");
        create(chosenRecord(arguments[1]));
    } else if (command == "open") {
        open(arguments);
    } else if (command == "list") {
        list(arguments);
    } else if (command == "more") {
        requireArguments(arguments, 1, "more");
        more();
    } else if (command == "opened") {
        requireArguments(arguments, 1, "opened");
        listOpened();
    } else if (command == "use") {
        requireArguments(arguments, 2, "use НОМЕР");
        use(arguments[1]);
    } else if (command == "close") {
        close(arguments);
    } else if (command == "postpone") {
        postpone(arguments);
    } else if (command == "postponed") {
        requireArguments(arguments, 1, "postponed");
        listPostponed();
    } else if (command == "resume") {
        requireArguments(arguments, 2, "resume НОМЕР");
        resume(arguments[1]);
    } else if (command == "drop") {
        drop(arguments);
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
        mark(command == "mark");
    } else if (command == "save") {
        requireArguments(arguments, 1, "save");
        save();
    } else if (command == "history") {
        requireArguments(arguments, 1, "history");
        history_ = protocol::HistoryQuery{current().record, current().id, 0, kHistoryItems};
        showHistoryPart();
    } else if (command == "revert") {
        revert(arguments);
    } else if (command == "carry") {
        requireArguments(arguments, 1, "carry");
        resolve(ConflictAction::Carry);
    } else if (command == "compare") {
        requireArguments(arguments, 1, "compare");
        resolve(ConflictAction::Compare);
    } else if (command == "mine" || command == "theirs") {
        requireArguments(arguments, 2, "mine НОМЕР или theirs НОМЕР");
        choose(arguments[1], command == "mine" ? Choice::Mine : Choice::Theirs);
    } else if (command == "reload") {
        reload(arguments);
    } else if (command == "watch") {
        watch(arguments);
    } else if (command == "traffic") {
        requireArguments(arguments, 1, "traffic");
        showTraffic();
    } else {
        throw UsageError("Неизвестная команда, список команд - help");
    }
}

void Console::create(const std::string& record) {
    current_ = workspace_.create(record);
    output_ << "Новая запись " << record << ' ' << current_->id.toString() << '\n';
}

void Console::open(const Arguments& arguments) {
    // Одно имя Record - это забытый id, а не номер.
    if (arguments.size() == 2 && !kernel::isValidName(arguments[1])) {
        if (rows_.empty()) {
            throw UsageError(kNoList);
        }
        open(rows_[parseNumber(arguments[1], rows_.size()) - 1]);
        return;
    }
    requireArguments(arguments, 3, "open НОМЕР или open RECORD ID");
    const std::optional<kernel::Uuid> id = kernel::Uuid::parse(arguments[2]);
    if (!id) {
        throw UsageError("Неверный id: " + arguments[2]);
    }
    open(RecordKey{arguments[1], *id});
}

void Console::list(const Arguments& arguments) {
    if (arguments.size() == 1) {
        showCatalog({});
        return;
    }
    if (arguments[1].starts_with('~')) {
        // Кавычки для нескольких слов здесь не нужны: кроме текста, у поиска ничего нет.
        std::string text = arguments[1].substr(1);
        for (std::size_t i = 2; i < arguments.size(); ++i) {
            text += ' ' + arguments[i];
        }
        showCatalog(text);
        return;
    }
    Arguments named = arguments;
    named[1] = chosenRecord(arguments[1]);
    kernel::ListQuery query = parseList(named, workspace_.schema());
    const std::string record = query.record;
    showListPart(std::move(query), true);
    // Только здесь, а не в more: список могли тем временем закрыть.
    workspace_.openList(record);
}

void Console::showCatalog(const std::string& text) {
    const auto readable =
        wait<protocol::Catalog>([&](const auto& done) { workspace_.fetchCatalog(done); });
    std::vector<CatalogItem> found =
        findInCatalog(buildCatalog(workspace_.schema(), readable), text);
    if (found.empty()) {
        // Прежний каталог и его номера остаются.
        output_ << (text.empty() ? "Доступных вам картотек нет. Права выдаёт администратор базы\n"
                                 : "Картотек с текстом \"" + text + "\" нет. Все - list\n");
        return;
    }
    catalog_ = CatalogPages(std::move(found));
    shown_ = Shown::Catalog;
    catalog_.printNext(output_);
}

std::string Console::chosenRecord(const std::string& text) const {
    if (workspace_.schema().find(text)) {
        return text;
    }
    if (!text.empty() && text.find_first_not_of("0123456789") == std::string::npos) {
        return catalog_.record(text);
    }
    throw UsageError("Нет картотеки " + text + ". Найти - list ~ТЕКСТ, все - list");
}

void Console::more() {
    if (shown_ == Shown::Catalog) {
        catalog_.printNext(output_);
        return;
    }
    if (shown_ == Shown::History) {
        if (!history_) {
            throw UsageError("Это была вся история");
        }
        showHistoryPart();
        return;
    }
    if (!list_) {
        throw UsageError(rows_.empty() ? kNoList : "Это были все записи");
    }
    showListPart(*list_, false);
}

void Console::showListPart(kernel::ListQuery query, bool fresh) {
    const auto page =
        wait<kernel::ListPage>([&](const auto& done) { workspace_.list(query, done); });
    // Не раньше ответа: если сервер отказал, прежний список и его номера остаются.
    if (fresh) {
        rows_.clear();
        shown_ = Shown::List;
    }
    for (const kernel::ListRow& row : page.rows) {
        rows_.push_back({query.record, row.id});
        output_ << "  " << rows_.size() << ". " << describe(row, query.fields) << '\n';
    }
    if (rows_.empty()) {
        output_ << "Записей нет\n";
    }
    if (page.next) {
        output_ << "Это не все, дальше - more\n";
        query.after = page.next;
        list_ = std::move(query);
    } else {
        list_.reset();
    }
}

void Console::showHistoryPart() {
    protocol::HistoryQuery query = history_.value();
    const auto history =
        wait<protocol::History>([&](const auto& done) { workspace_.fetchHistory(query, done); });
    const auto descriptor = workspace_.schema().get(query.record);
    const Presentations names = presentations(references(*descriptor, history));
    const RecordKey key{query.record, query.id};
    const std::vector<RecordKey> opened = workspace_.opened();
    const bool isOpened = std::find(opened.begin(), opened.end(), key) != opened.end();
    for (const protocol::HistoryItem& item : history.items) {
        printHistoryItem(output_, *descriptor, item, isOpened ? &workspace_.record(key) : nullptr,
                         names);
    }
    shown_ = Shown::History;
    if (history.items.empty()) {
        output_ << "Истории нет: запись ещё не сохраняли или её нельзя читать\n";
    } else if (query.before == 0) {
        output_ << "Вернуть прежнюю версию - revert ВЕРСИЯ\n";
    }
    if (history.more) {
        output_ << "Это не всё, дальше - more\n";
        query.before = history.items.back().version;
        history_ = std::move(query);
    } else {
        history_.reset();
    }
}

void Console::revert(const Arguments& arguments) {
    const bool agreed = arguments.size() == 3 && arguments[2] == "yes";
    if (arguments.size() != 2 && !agreed) {
        throw UsageError("Формат команды: revert ВЕРСИЯ [yes]");
    }
    const RecordKey key = current();
    const std::int64_t last = workspace_.record(key).version();
    if (last == 0) {
        throw UsageError("Запись ещё ни разу не сохраняли, прежних версий у неё нет");
    }
    const auto version =
        static_cast<std::int64_t>(parseNumber(arguments[1], static_cast<std::size_t>(last)));
    if (!agreed && workspace_.isModified(key)) {
        throw UsageError("Несохранённые изменения пропадут. Если они не нужны: revert " +
                         arguments[1] + " yes");
    }
    wait<void>([&](const auto& done) { workspace_.revert(key, version, done); });
    show();
    output_ << (workspace_.isModified(key)
                    ? "Запись как в версии " + arguments[1] +
                          ". Сохранить - save, отказаться - reload yes\n"
                    : "Запись и сейчас такая же, как в версии " + arguments[1] + '\n');
}

Presentations Console::presentations(const std::set<RecordKey>& records) {
    if (records.empty()) {
        return {};
    }
    return wait<Presentations>(
        [&](const auto& done) { workspace_.fetchPresentations(records, done); });
}

void Console::open(const RecordKey& key) {
    try {
        wait<void>([&](const auto& done) { workspace_.open(key, done); });
    } catch (const RecordMissing&) {
        // Прежняя текущая запись остаётся.
        output_ << "Не открыто: записи нет\n";
        return;
    }
    current_ = key;
    show();
    // Если правки есть, это и могут быть отложенные.
    if (postponedOf(key) != nullptr && !workspace_.isModified(key)) {
        output_ << "Правки этой записи вы отложили: postponed, затем resume НОМЕР\n";
    }
}

void Console::listOpened() {
    const std::vector<RecordKey> keys = listed();
    if (keys.empty()) {
        output_ << "Открытых записей нет\n";
    }
    const std::size_t loaded = workspace_.opened().size();
    for (std::size_t i = 0; i < keys.size(); ++i) {
        output_ << (keys[i] == current_ ? "* " : "  ") << i + 1 << ". " << listedTitle(keys[i]);
        if (i >= loaded) {
            output_ << ": use " << i + 1;
        }
        output_ << '\n';
    }
    for (const std::string& record : workspace_.lists()) {
        output_ << "  Список " << record << ": list " << record << '\n';
    }
}

void Console::use(const std::string& number) {
    const std::vector<RecordKey> keys = listed();
    if (keys.empty()) {
        throw UsageError("Открытых записей нет");
    }
    const std::size_t index = parseNumber(number, keys.size()) - 1;
    if (index >= workspace_.opened().size()) {
        open(keys[index]);
        return;
    }
    current_ = keys[index];
    show();
}

void Console::close(const Arguments& arguments) {
    if (arguments.size() == 1 || (arguments.size() == 2 && arguments[1] == "yes")) {
        workspace_.close(confirmed(arguments));
        output_ << "Закрыто\n";
        leaveCurrent();
    } else if (arguments.size() <= 3 &&
               (arguments[1] == "all" || arguments[1] == "records" || arguments[1] == "lists")) {
        closeMany(arguments);
    } else if (arguments.size() == 2) {
        closeList(arguments[1]);
    } else {
        throw UsageError(kCloseUsage);
    }
}

void Console::closeList(const std::string& record) {
    if (!workspace_.schema().find(record)) {
        throw UsageError("Нет такого Record: " + record + ". " + kCloseUsage);
    }
    const std::vector<std::string>& lists = workspace_.lists();
    if (current_ && current_->record == record &&
        std::find(lists.begin(), lists.end(), record) == lists.end()) {
        throw UsageError("Список " + record +
                         " не открыт. Текущую запись закрывает close без имени");
    }
    workspace_.closeList(record);
    forgetShown(record);
    output_ << "Список закрыт\n";
}

void Console::closeMany(const Arguments& arguments) {
    const bool lists = arguments[1] != "records";
    const bool records = arguments[1] != "lists";
    const std::vector<std::string> except = arguments.size() == 3
                                                ? parseExcept(arguments[2], workspace_.schema())
                                                : std::vector<std::string>{};
    if ((!lists || workspace_.lists().empty()) && (!records || listed().empty())) {
        if (lists && records) {
            output_ << "Открытых записей и списков нет\n";
        } else if (records) {
            output_ << "Открытых записей нет\n";
        } else {
            output_ << "Открытых списков нет"
                    << (listed().empty() ? "" : ". Записи закрывает close records") << '\n';
        }
        return;
    }
    const std::vector<std::string> closedLists =
        lists ? workspace_.closeLists(except) : std::vector<std::string>{};
    for (const std::string& record : closedLists) {
        forgetShown(record);
    }
    const std::vector<RecordKey> closedRecords =
        records ? workspace_.closeRecords(except) : std::vector<RecordKey>{};
    if (!closedLists.empty()) {
        output_ << "Закрыты списки: " << joined(closedLists) << '\n';
    }
    if (!closedRecords.empty()) {
        output_ << "Закрыто записей: " << closedRecords.size() << '\n';
    }
    if (closedLists.empty() && closedRecords.empty()) {
        output_ << "Закрывать нечего\n";
    }
    if (lists && !workspace_.lists().empty()) {
        output_ << "Остались открытыми списки: " << joined(workspace_.lists()) << '\n';
    }
    if (records && !listed().empty()) {
        output_ << "Остались открытыми записи:\n";
        for (const RecordKey& key : listed()) {
            output_ << "  " << listedTitle(key) << '\n';
        }
    }
    if (current_ &&
        std::find(closedRecords.begin(), closedRecords.end(), *current_) != closedRecords.end()) {
        leaveCurrent();
    }
}

void Console::forgetShown(const std::string& record) {
    if (!rows_.empty() && rows_.front().record == record) {
        list_.reset();
        rows_.clear();
    }
}

void Console::postpone(const Arguments& arguments) {
    const bool replace = arguments.size() == 2 && arguments[1] == "replace";
    if (arguments.size() != 1 && !replace) {
        throw UsageError("Формат команды: postpone [replace]");
    }
    const RecordKey key = current();
    std::optional<kernel::Uuid> replaces;
    if (const protocol::Postponed* previous = replace ? postponedOf(key) : nullptr) {
        replaces = previous->id;
    }
    try {
        wait<void>([&](const auto& done) { workspace_.postpone(key, replaces, done); });
    } catch (const PostponeConflict& conflict) {
        output_ << "Не отложено: у этой записи уже есть отложенные правки, "
                << shownValue(conflict.existing().time)
                << ".\nДальше: postpone replace - заменить их этими, close yes - оставить их, "
                   "а эти отбросить\n";
        return;
    }
    output_ << "Отложено. Продолжить на любом устройстве: postponed, затем resume НОМЕР\n";
    leaveCurrent();
}

void Console::listPostponed() {
    numbered_.clear();
    if (workspace_.postponed().empty()) {
        output_ << "Отложенного нет\n";
    }
    for (const protocol::Postponed& item : workspace_.postponed()) {
        numbered_.push_back(item.id);
        output_ << "  " << numbered_.size() << ". " << item.record << ' '
                << item.recordId.toString() << ", отложена " << shownValue(item.time) << '\n';
    }
}

void Console::resume(const std::string& number) {
    const kernel::Uuid id = numbered(number);
    const auto resumed =
        wait<ResumedRecord>([&](const auto& done) { workspace_.resume(id, done); });
    current_ = resumed.key;
    for (const std::string& lost : resumed.lost) {
        output_ << "Правка не подходит к этой версии: " << lost << '\n';
    }
    show();
    if (workspace_.isOutdated(resumed.key)) {
        output_ << "Пока правки были отложены, запись изменили.\n" << kConflictActions;
    }
}

void Console::drop(const Arguments& arguments) {
    const bool agreed = arguments.size() == 3 && arguments[2] == "yes";
    if (arguments.size() != 2 && !agreed) {
        throw UsageError("Формат команды: drop НОМЕР yes");
    }
    const kernel::Uuid id = numbered(arguments[1]);
    if (!agreed) {
        throw UsageError("Отложенные правки пропадут. Если они не нужны: drop " + arguments[1] +
                         " yes");
    }
    workspace_.dropPostponed(id);
    output_ << "Удалено из отложенного\n";
}

void Console::leaveCurrent() {
    const std::vector<RecordKey> keys = workspace_.opened();
    if (keys.empty()) {
        current_.reset();
    } else {
        current_ = keys.back();
        output_ << "Текущая запись: " << title(*current_) << '\n';
    }
}

void Console::show() {
    // Копия: пока идёт ответ, запись могут закрыть на другом устройстве.
    const RecordKey key = current();
    std::set<RecordKey> records = references(workspace_.record(key));
    records.merge(references(workspace_.record(key).descriptor(), workspace_.differences(key)));
    const Presentations names = presentations(records);
    output_ << title(key) << '\n';
    printValues(output_, workspace_.record(key), names);
    if (!workspace_.differences(key).empty()) {
        print(workspace_.differences(key), names);
        printNextStep();
    }
}

void Console::set(const Arguments& arguments) {
    if (arguments.size() != 2 && arguments.size() != 3) {
        throw UsageError("Формат команды: set ПОЛЕ [ЗНАЧЕНИЕ], значение с пробелами - в двойных "
                         "кавычках");
    }
    const std::string& name = arguments[1];
    std::optional<std::string> text;
    if (arguments.size() == 3) {
        text = arguments[2];
    }
    workspace_.edit(current(), [&](kernel::Record& record) {
        record.set(name, fieldValue(record.descriptor().fields, name, text));
    });
}

void Console::add(const Arguments& arguments) {
    if (arguments.size() < 3) {
        throw UsageError("Формат команды: add ЧАСТЬ ПОЛЕ=ЗНАЧЕНИЕ ...");
    }
    std::size_t number = 0;
    workspace_.edit(current(), [&](kernel::Record& record) {
        kernel::TablePart& part = record.tablePart(arguments[1]);
        const kernel::FieldSet& fields = record.descriptor().findTablePart(arguments[1])->fields;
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
        number = part.size();
    });
    output_ << "Добавлена строка " << number << '\n';
}

void Console::remove(const std::string& part, const std::string& number) {
    workspace_.edit(current(), [&](kernel::Record& record) {
        kernel::TablePart& rows = record.tablePart(part);
        if (rows.size() == 0) {
            throw UsageError("В части " + part + " нет строк");
        }
        const std::size_t index = parseNumber(number, rows.size()) - 1;
        // Копия: removeRow меняет вектор, внутри которого лежит id.
        const kernel::Uuid id = rows.rows()[index].id();
        rows.removeRow(id);
    });
}

void Console::mark(bool deleted) {
    workspace_.edit(current(), [deleted](kernel::Record& record) { record.setDeleted(deleted); });
}

void Console::save() {
    const RecordKey& key = current();
    if (workspace_.isOutdated(key)) {
        printConflict(key);
        return;
    }
    try {
        const auto saved =
            wait<protocol::SavedRecord>([&](const auto& done) { workspace_.save(key, done); });
        output_ << (saved.stamp ? "Сохранено, версия " : "Изменений нет, версия ") << saved.version
                << '\n';
    } catch (const CommitConflict& conflict) {
        if (conflict.actual() == 0) {
            output_ << "Не сохранено: записи в базе нет\n";
        } else {
            printConflict(key);
        }
    } catch (const CommitInvalid& invalid) {
        output_ << "Не сохранено:\n";
        for (const kernel::ValidationError& error : invalid.errors()) {
            output_ << "  " << errorPlace(workspace_.record(key).descriptor(), error.path) << ": "
                    << error.message << '\n';
        }
    } catch (const ServerError& error) {
        output_ << "Не сохранено: " << error.what() << '\n';
    } catch (const ConnectionError& error) {
        throw ConnectionError(std::string(error.what()) + ". Неизвестно, сохранена ли запись");
    }
}

void Console::reload(const Arguments& arguments) {
    const RecordKey& key = confirmed(arguments);
    wait<std::vector<Difference>>(
        [&](const auto& done) { workspace_.resolve(key, ConflictAction::Reload, done); });
    show();
}

void Console::resolve(ConflictAction action) {
    const RecordKey key = current();
    printDifferences(wait<std::vector<Difference>>(
        [&](const auto& done) { workspace_.resolve(key, action, done); }));
}

void Console::choose(const std::string& number, Choice choice) {
    const RecordKey& key = current();
    const std::size_t count = workspace_.differences(key).size();
    if (count == 0) {
        throw UsageError("Выбирать нечего: сначала carry или compare");
    }
    workspace_.choose(key, parseNumber(number, count) - 1, choice);
    printDifferences(workspace_.differences(key));
}

void Console::watch(const Arguments& arguments) {
    if (arguments.size() < 3) {
        throw UsageError("Формат команды: watch СЕКУНДЫ RECORD ...");
    }
    const std::size_t seconds = parseNumber(arguments[1], kMaxWatchSeconds);
    const std::vector<std::string> records(arguments.begin() + 2, arguments.end());
    wait<void>([&](const auto& done) { workspace_.subscribe(records, done); });
    output_ << "Жду изменений " << seconds << " с\n";
    output_.flush();

    using Clock = std::chrono::steady_clock;
    const auto end =
        Clock::now() + std::chrono::seconds(static_cast<std::chrono::seconds::rep>(seconds));
    for (auto now = Clock::now(); now < end; now = Clock::now()) {
        queue_.runUntil([this] { return !heard_.empty() || refused_; },
                        std::chrono::ceil<std::chrono::milliseconds>(end - now));
        print(std::exchange(heard_, {}));
        requireAccepted();
    }
    output_ << "Ожидание закончено\n";
}

void Console::showTraffic() {
    const Traffic total = workspace_.traffic();
    output_ << "Отправлено " << total.sent << " байт, принято " << total.received
            << ". С прошлой команды traffic: отправлено " << total.sent - shownTraffic_.sent
            << ", принято " << total.received - shownTraffic_.received << '\n';
    shownTraffic_ = total;
}

void Console::print(const std::vector<protocol::ChangedRecord>& changes) {
    for (const protocol::ChangedRecord& change : changes) {
        output_ << "Изменена " << change.record << ' ' << change.id.toString() << ": версия "
                << change.version << '\n';
    }
    // Уведомление видно сразу, а не после конца ожидания.
    output_.flush();
}

void Console::printDifferences(std::vector<Difference> differences) {
    const auto descriptor = workspace_.schema().get(current().record);
    print(differences, presentations(references(*descriptor, differences)));
    printNextStep();
}

void Console::print(const std::vector<Difference>& differences, const Presentations& names) {
    const kernel::Record& record = workspace_.record(current());
    for (std::size_t i = 0; i < differences.size(); ++i) {
        const std::string number = std::to_string(i + 1);
        output_ << "  " << number << ". " << describe(differences[i].edit, record, names);
        switch (differences[i].choice) {
        case Choice::Undecided:
            output_ << " - выберите: mine " << number << " или theirs " << number;
            break;
        case Choice::Mine:
            output_ << " - оставлено ваше";
            break;
        case Choice::Theirs:
            output_ << " - оставлено как на сервере";
            break;
        }
        output_ << '\n';
    }
}

void Console::printConflict(const RecordKey& key) {
    output_ << "Не сохранено: запись уже изменили, у вас версия "
            << workspace_.record(key).version() << ".\n"
            << kConflictActions;
}

void Console::printNextStep() {
    const RecordKey& key = current();
    if (workspace_.differences(key).empty()) {
        output_ << "Готово: " << title(key) << '\n';
    } else {
        output_ << "Пока выбрано не всё, запись нельзя изменить и сохранить\n";
    }
}

std::vector<RecordKey> Console::listed() const {
    std::vector<RecordKey> keys = workspace_.opened();
    for (const RecordKey& key : workspace_.elsewhere()) {
        keys.push_back(key);
    }
    return keys;
}

std::string Console::listedTitle(const RecordKey& key) const {
    const std::vector<RecordKey> loaded = workspace_.opened();
    return std::find(loaded.begin(), loaded.end(), key) != loaded.end()
               ? title(key)
               : key.record + ' ' + key.id.toString() + ", здесь не загружена";
}

std::string Console::title(const RecordKey& key) const {
    const kernel::Record& record = workspace_.record(key);
    std::string text = key.record + ' ' + key.id.toString();
    if (record.isNew()) {
        text += ", новая, ещё не сохранена";
    } else {
        text += ", версия " + std::to_string(record.version());
        if (workspace_.isModified(key)) {
            text += ", есть несохранённые изменения";
        }
        if (workspace_.isOutdated(key)) {
            text += ", на сервере уже другая";
        }
        if (workspace_.isClosedElsewhere(key)) {
            text += ", закрыта на другом устройстве";
        }
    }
    if (record.isDeleted()) {
        text += ", помечена на удаление";
    }
    return text;
}

const protocol::Postponed* Console::postponedOf(const RecordKey& key) const {
    for (const protocol::Postponed& item : workspace_.postponed()) {
        if (item.record == key.record && item.recordId == key.id) {
            return &item;
        }
    }
    return nullptr;
}

const kernel::Uuid& Console::numbered(const std::string& number) const {
    if (numbered_.empty()) {
        throw UsageError("Сначала postponed: номер берётся из показанного списка");
    }
    return numbered_[parseNumber(number, numbered_.size()) - 1];
}

const RecordKey& Console::current() const {
    if (!current_) {
        throw UsageError("Нет открытой записи. Картотеки - list, открытые записи - opened");
    }
    return *current_;
}

const RecordKey& Console::confirmed(const Arguments& arguments) const {
    const std::string& command = arguments[0];
    const bool agreed = arguments.size() == 2 && arguments[1] == "yes";
    if (arguments.size() != 1 && !agreed) {
        throw UsageError("Формат команды: " + command + " [yes]");
    }
    const RecordKey& key = current();
    if (!agreed && workspace_.isModified(key)) {
        throw UsageError("Несохранённые изменения пропадут. Если они не нужны: " + command +
                         " yes");
    }
    return key;
}

int runConsole(const ConsoleOptions& options, std::string password, std::istream& input,
               std::ostream& output, std::ostream& errors) {
    const int restart = options.prompt ? kRestartCode : 1;
    try {
        Console console(options, password, output);
        for (;;) {
            const std::optional<std::string> line = console.readLine(input);
            if (!line || !console.execute(*line)) {
                return 0;
            }
        }
    } catch (const RestartNeeded& error) {
        errors << error.what() << '\n';
        return restart;
    } catch (const ServerError& error) {
        // Сервер обновили, пока вводили пароль.
        errors << error.what() << '\n';
        return error.code() == protocol::ErrorCode::VersionMismatch ? restart : 1;
    } catch (const std::exception& error) {
        errors << error.what() << '\n';
        return 1;
    }
}

} // namespace platform::client
