#pragma once

#include <platform/client/AsyncConnection.hpp>
#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordEdits.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace platform::client {

class DelayedTask;
class DraftStore;

// Действие с записью сейчас невозможно. Текст - для пользователя.
class WorkspaceError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Записи нет или её нельзя читать: сервер этого не различает (D-078).
class RecordMissing : public WorkspaceError {
public:
    RecordMissing();
};

// Эту запись уже отложили на другом устройстве (D-095). Правки на месте, ничего не изменилось.
class PostponeConflict : public WorkspaceError {
public:
    explicit PostponeConflict(protocol::Postponed existing);

    const protocol::Postponed& existing() const noexcept { return existing_; }

private:
    protocol::Postponed existing_;
};

struct RecordKey {
    std::string record;
    kernel::Uuid id;

    friend auto operator<=>(const RecordKey&, const RecordKey&) = default;
};

// По чему узнают записи (D-135), в том числе те, которые читать нельзя (D-138). Нет записи в
// наборе - нет её самой или представления у Record. Тогда показывают id.
using Presentations = std::map<RecordKey, kernel::Value>;

// Что делать, если запись уже изменили (D-094).
enum class ConflictAction {
    // Перенести мои правки: выбирать нужно только там, где правки совпали.
    Carry,
    // Сравнить: пользователь решает о каждой правке.
    Compare,
    // Открыть заново: свои правки пропадают. Подтверждение спрашивает вызывающий.
    Reload
};

enum class Choice { Undecided, Mine, Theirs };

// Правка пользователя, которой нет в версии с сервера, и что с ней делать.
struct Difference {
    kernel::RecordEdit edit;
    Choice choice = Choice::Undecided;
};

// Что стало с открытой записью, которую изменили на сервере.
enum class RecordUpdate {
    // Своих правок не было, запись уже свежая.
    Refreshed,
    // Есть свои правки: они на месте, дальше resolve.
    Outdated,
    // Записи больше нет или её нельзя читать. Открытая осталась как была.
    Missing
};

// Что тот же пользователь сделал с записью на другом устройстве (D-090).
enum class FormUpdate {
    // Открыл. Здесь она не загружена, пока не вызвать open.
    Opened,
    // Закрыл: здесь она тоже закрыта.
    Closed,
    // Закрыл, но здесь она остаётся открытой: у неё есть свои правки или она ждёт сервера.
    Kept
};

// Приходят отдельными задачами Executor, поэтому из них можно вызывать всё, в том числе уничтожить
// рабочее место.
struct WorkspaceEvents {
    // Записи из subscribe, которые сохранили другие (D-085). Сохранённое, пока связи не было, сюда
    // не попадает: после restored своё нужно перечитать.
    std::function<void(const std::vector<protocol::ChangedRecord>&)> changed = {};
    // Открытую запись изменили на сервере.
    std::function<void(const RecordKey&, RecordUpdate)> updated = {};
    // Своё сохранение прошло. Сервер о нём не сообщает, а списки от него меняются, в том числе
    // от записей, которые тем же пакетом изменил модуль.
    std::function<void(const RecordKey&)> saved = {};
    // Открытое изменили на другом устройстве. После Opened и Closed запись здесь не открыта, даже
    // если была открыта раньше. То, что изменилось до ответа на login, - уже в opened и elsewhere.
    std::function<void(const RecordKey&, FormUpdate)> formUpdated = {};
    // Сервер помнит уже protocol::kMaxOpenForms открытых форм и больше не принимает (D-135): count
    // записей и списков открыты только здесь, на других устройствах их не будет. Приходит, когда
    // таких становится больше.
    std::function<void(std::size_t count)> formsLimited = {};
    // На другом устройстве открыли или закрыли список записей: открытые - в lists.
    std::function<void()> listsChanged = {};
    // На другом устройстве что-то отложили, сохранили отложенное или удалили: список в postponed.
    std::function<void()> postponedChanged = {};
    // Связи нет, reason - текст для пользователя. Рабочее место подключается заново само. Приходит
    // при обрыве и после каждой неудачной попытки.
    std::function<void(const std::string& reason)> lost = {};
    // Связь снова есть, пакеты без ответа повторены, открытые записи сверены.
    std::function<void()> restored = {};
    // Связи нет, и само рабочее место больше не подключается: пароль не подошёл или у сервера
    // другая версия. Правки на месте, продолжить можно через login.
    std::function<void(const ServerError&)> refused = {};
    // Черновики на диск не пишутся, reason - текст для пользователя. Работать можно дальше. Один
    // раз, пока запись снова не удастся.
    std::function<void(const std::string& reason)> draftsFailed = {};
};

// Что нашлось в черновиках при первом входе (D-092).
struct RecoveredDrafts {
    // Открыты вместе с несохранёнными правками.
    std::vector<RecordKey> edited = {};
    // Открыты и сохранены: прошлый запуск не дождался ответа на пакет, а сейчас ответ получен.
    std::vector<RecordKey> saved = {};
    // Что вернуть не удалось, тексты для пользователя.
    std::vector<std::string> problems = {};
};

// Отложенная запись, которую открыли, чтобы продолжить.
struct ResumedRecord {
    RecordKey key;
    // Правки, которые больше не подходят к описанию Record, тексты для пользователя.
    std::vector<std::string> lost = {};
};

// Рабочее место пользователя в одной информационной базе (D-096): открытые записи, их правки,
// сохранение, конфликты и кэш в памяти. Окна и консоль работают с записями только через него.
//
// После обрыва подключается само (D-093): правки остаются, запросы без ответа повторяются, их
// Callback приходит уже после подключения. Новые запросы к серверу, пока связи нет, бросают
// WorkspaceError; править, закрывать и создавать записи можно.
//
// Несохранённые правки сами пишутся в зашифрованные черновики, через секунду после правки (D-092).
// Выход из программы их не удаляет: записи с правками снова откроет первый вход следующего запуска.
// Лишним черновик становится, когда запись сохранили, закрыли или вернули к версии с сервера.
//
// Что открыто, одно на всех устройствах пользователя (D-090): список хранит сервер, и он переживает
// выход из программы. Открытое и закрытое здесь открывается и закрывается и на остальных. Правки и
// новые записи, которые ещё не сохраняли, есть только здесь.
//
// Чтобы продолжить правку на другом устройстве, её откладывают (D-091): правки уходят на сервер, но
// не в саму запись, и видит их только их автор. Отложенное удаляется, когда его сохранили из
// открытой записи или вызвали dropPostponed. Открыть и закрыть его можно сколько угодно раз.
//
// Вызовы не ждут сервера. Правила те же, что у AsyncConnection: всё в одном потоке, каждый Callback
// вызывается ровно один раз, пока жив объект, уничтожить объект можно и из него. Методы с key
// бросают WorkspaceError, если запись не открыта; тогда Callback не вызывается.
class Workspace {
public:
    // Подключается только login. drafts - каталог черновиков, обычно userDraftsFolder(); пусто -
    // черновиков нет.
    Workspace(ServerAddress address, std::string infobase, SchemaOf schemaOf,
              std::filesystem::path drafts, Executor executor, WorkspaceEvents events,
              ConnectionTimeouts timeouts = {});
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;
    ~Workspace();

    // Схема модулей базы (D-116). До первого входа пуста, потом не меняется: если у базы стал
    // другой набор модулей, рабочее место отказывается подключаться (refused), нужно новое.
    const kernel::Schema& schema() const noexcept { return schema_; }
    // За всё время работы, вместе с прежними соединениями.
    Traffic traffic() const noexcept;

    // Подключается, выбирает базу и входит. Не удалось - ответом ServerError или ConnectionError, и
    // login можно вызвать ещё раз. После events.refused так же продолжают работу, но только под тем
    // же пользователем. WorkspaceError, если вход уже выполнен или рабочее место подключается само.
    // Логин и пароль остаются в памяти для подключения после обрыва.
    void login(const std::string& login, const std::string& password, Callback<User> done);
    // Вход выполнен и связь есть, насколько известно.
    bool isOnline() const noexcept { return link_ == Link::Online; }
    // Заполнено, когда пришёл ответ на первый удачный login, и больше не меняется.
    const RecoveredDrafts& recovered() const noexcept { return recovered_; }
    // О каких Record сообщать в events.changed. Заменяет прежний набор. За открытыми записями
    // рабочее место следит само. KernelError, если такого Record нет.
    void subscribe(const std::vector<std::string>& records, Callback<void> done);

    // Открытые записи в том порядке, в котором их открыли.
    std::vector<RecordKey> opened() const;
    // Записи, которые пользователь открыл на других устройствах или в прошлый раз, а здесь они ещё
    // не загружены: это делает open. Известны с ответа на login.
    const std::vector<RecordKey>& elsewhere() const noexcept { return elsewhere_; }
    // Запись закрыли на другом устройстве, а здесь она осталась. open откроет её снова и там.
    bool isClosedElsewhere(const RecordKey& key) const;
    // Отложенное пользователем, от давнего к новому. Известно с ответа на login.
    const std::vector<protocol::Postponed>& postponed() const noexcept { return postponed_; }
    // Сервер сейчас узнаёт, что здесь открыли, закрыли и удалили из отложенного. Если выйти раньше,
    // может не узнать.
    bool isSharing() const noexcept { return sharing_; }
    // Ссылка действительна до следующего вызова не-const метода и до следующей задачи Executor.
    const kernel::Record& record(const RecordKey& key) const;
    // Есть что терять при закрытии: несохранённые правки или незаконченный выбор.
    bool isModified(const RecordKey& key) const;
    // У записи есть правки, а на сервере она уже другая: сохранить нельзя, дальше resolve.
    bool isOutdated(const RecordKey& key) const;

    // Часть списка записей (D-097, D-102). Каждый вызов - запрос к серверу: в кэш строки не
    // попадают, и за изменениями в них рабочее место не следит, для этого есть subscribe. Без права
    // читать Record часть пустая, как у пустой таблицы. ServerError с кодом BadRequest - запрос не
    // подходит к описанию Record, ResponseTooLarge - нужно просить меньше строк.
    void list(const kernel::ListQuery& query, Callback<kernel::ListPage> done);
    // Какие картотеки доступны пользователю (D-133). Каждый вызов - запрос к серверу: права могли
    // измениться. Показать их помогает buildCatalog.
    void fetchCatalog(Callback<protocol::Catalog> done);
    // По чему узнают записи, на которые ведут ссылки (D-135). Каждый вызов - запрос к серверу:
    // представление меняется отдельно от записи, где стоит ссылка. Записей может быть сколько
    // угодно. KernelError, если такого Record нет.
    void fetchPresentations(const std::set<RecordKey>& records, Callback<Presentations> done);
    // Кто, когда и что изменил в записи (D-136), от нового к старому. Запись может быть и не
    // открыта. Без права читать её история пустая. Следующая часть - с before, равным последней
    // версии из этой.
    void fetchHistory(const protocol::HistoryQuery& query, Callback<protocol::History> done);
    // Record, чьи списки открыты у пользователя. Они одни на всех его устройствах, а отбор и место
    // в списке у каждого свои (D-095). Известны с ответа на login.
    const std::vector<std::string>& lists() const noexcept { return lists_; }
    // Открывает и закрывает список на всех устройствах. Можно и без связи: другие узнают после
    // подключения. Открыть открытый - не ошибка. KernelError, если такого Record нет;
    // WorkspaceError, если закрываемый список не открыт.
    void openList(const std::string& record);
    void closeList(const std::string& record);
    // Закрывает все списки, кроме перечисленных, и возвращает закрытые. Другие устройства узнают
    // обо всех сразу.
    std::vector<std::string> closeLists(const std::vector<std::string>& except);

    // Новая запись, сразу открытая. KernelError, если такого Record нет.
    RecordKey create(const std::string& record);
    // Открывает запись. Версия из кэша сверяется с сервером, и целиком запись приходит, только если
    // её там изменили. Уже открытая запись без правок становится свежей, с правками - остаётся как
    // есть, но может стать isOutdated. Нет записи - RecordMissing. KernelError, если такого Record
    // нет.
    //
    // Пока запись открыта, изменения с сервера приходят сами, о них сообщает events.updated.
    void open(const RecordKey& key, Callback<void> done);
    // Закрывает запись из opened или elsewhere. Если связи нет, другие устройства узнают об этом
    // после подключения. Несохранённое пропадает, спрашивает об этом вызывающий. Нельзя, пока
    // запись ждёт сервера.
    void close(const RecordKey& key);
    // Закрывает все записи из opened и elsewhere и возвращает закрытые. Остаются записи
    // перечисленных Record, записи с несохранёнными правками и те, что ждут сервера. Другие
    // устройства узнают обо всех сразу.
    std::vector<RecordKey> closeRecords(const std::vector<std::string>& except);

    // Меняет запись. Правка делается в копии: после исключения из change запись прежняя.
    // WorkspaceError, пока запись ждёт ответа сервера (D-096) или выбора правок. Сам change методов
    // Workspace не вызывает.
    void edit(const RecordKey& key, const std::function<void(kernel::Record&)>& change);
    // Сохраняет запись. Нельзя тогда же, когда нельзя править, и если запись isOutdated. Связь
    // оборвалась до ответа - пакет повторяется с тем же id и сохраняется один раз (D-046). После
    // отказа правки на месте. Запись не прошла проверку (D-119) - сразу CommitInvalid, до сервера
    // дело не доходит. Модуль на сервере мог дополнить запись, тогда она здесь уже такая, какой
    // сохранена.
    // CommitConflict - запись уже изменили, дальше resolve; остальные - как у
    // ServerConnection::commit. Запись больше предельного размера сообщения - сразу
    // protocol::ProtocolError.
    void save(const RecordKey& key, Callback<protocol::SavedRecord> done);

    // Делает запись такой, какой она была в версии version (D-136), вместе с пометкой на удаление.
    // Это обычные правки: их видно в record, сохраняет save, отбрасывает resolve с Reload. Прежние
    // несохранённые правки пропадают, спрашивает об этом вызывающий. Нельзя тогда же, когда нельзя
    // сохранить. WorkspaceError, если запись новая или такой версии нет.
    void revert(const RecordKey& key, std::int64_t version, Callback<void> done);

    // Берёт с сервера свежую версию записи и поступает с правками, как велит action. Отдаёт правки,
    // которых в ней нет. Пока среди них есть Undecided, запись ждёт выбора: их отдаёт differences,
    // а в самой записи - версия с сервера с правками Mine. Выбрано всё - запись снова обычная.
    // Можно вызвать ещё раз, не закончив выбор: он начнётся заново, правки не пропадут.
    // RecordMissing - записи больше нет, правки на месте. WorkspaceError, если запись новая.
    void resolve(const RecordKey& key, ConflictAction action,
                 Callback<std::vector<Difference>> done);
    // Пусто, если выбирать нечего. Номера не меняются, пока выбор не закончен.
    const std::vector<Difference>& differences(const RecordKey& key) const;
    void choose(const RecordKey& key, std::size_t index, Choice choice);

    // Откладывает правки записи, в том числе новой и с незаконченным выбором, и закрывает её на
    // всех устройствах. Правила модулей и обязательные поля не проверяются. Связь оборвалась до
    // ответа - запрос повторяется, а отложится одно. После отказа запись открыта, правки на месте.
    // PostponeConflict - у записи есть отложенное, которое эта правка не продолжает: replaces с его
    // номером заменяет его, close оставляет его. WorkspaceError, если правок нет.
    void postpone(const RecordKey& key, const std::optional<kernel::Uuid>& replaces,
                  Callback<void> done);
    // Открывает запись с отложенными правками. Если её с тех пор изменили, она сразу isOutdated.
    // Само отложенное остаётся до save. WorkspaceError - такого отложенного нет или запись открыта
    // и в ней есть свои правки. KernelError, если отложенное не подходит к описанию Record целиком.
    void resume(const kernel::Uuid& id, Callback<ResumedRecord> done);
    // Удаляет отложенное, без связи - после подключения. Спрашивает об этом вызывающий.
    // WorkspaceError, если его уже нет.
    void dropPostponed(const kernel::Uuid& id);

private:
    using Snapshot = std::shared_ptr<const kernel::RecordSnapshot>;

    struct Merge;
    struct Entry;
    // Номер запроса и действие, которое его отправляет.
    using Request = std::pair<const std::uint64_t, std::function<void()>>;

    enum class Link {
        // Нужен login.
        SignedOut,
        // Подключение и вход, в том числе пауза перед ними.
        Connecting,
        // Вход выполнен, идёт повтор пакетов и сверка записей.
        Restoring,
        Online
    };

    // Новое соединение вместо прежнего, вход после него - сам.
    void connect(std::chrono::milliseconds pause);
    void dropConnection();
    // Порядок D-093: подписка, запросы без ответа, список открытого, сверка открытых записей.
    void restore(const User& user);
    // Один из запросов restore выполнен. Последний заканчивает восстановление.
    void finishRestoring();
    // Соединения больше нет: подключиться заново.
    void lose(const std::string& reason);
    // Подключиться или войти не удалось. Причина - связь: ничего не делает, следом придёт lose.
    void refuse(const std::exception_ptr& failure);
    // Прекращает подключаться и отдаёт причину тому, кто ждёт login.
    void refuseLogin(std::exception_ptr failure);
    // WorkspaceError, если связи нет.
    void requireOnline() const;

    // Запрос, который хранится в requests_ до ответа: после обрыва он уйдёт ещё раз. send получает
    // Callback и отправляет с ним запрос через connection_.
    template <typename T> Request prepare(std::function<void(Callback<T>)> send, Callback<T> done);
    // Отправляет такой запрос. WorkspaceError, если связи нет.
    template <typename T> void request(std::function<void(Callback<T>)> send, Callback<T> done);
    // Пакет с правками записи и с id из sent.commit.
    Request prepareCommit(const Entry& sent, Callback<protocol::SavedRecord> done);
    // CommitInvalid, если изменённую запись сохранять нельзя, WorkspaceError - сломалась проверка.
    void checkRecord(const kernel::Record& record) const;
    void sendSubscription(Callback<void> done);
    // Уведомления о Record приходят до конца работы.
    void follow(const std::string& record);

    void hear(const std::vector<protocol::ChangedRecord>& changes);
    // Если слышали о версии новее, чем у записи, загружает её или помечает.
    void settle(Entry& entry);
    // Сверяет открытую запись с сервером. checked зовётся, если ответ пришёл.
    void check(const RecordKey& key, std::function<void()> checked);
    // Без правок запись становится такой, как fresh, с правками - помечается. nullopt - запись уже
    // такая, уже помечена или ждёт ответа сервера.
    std::optional<RecordUpdate> takeFresh(Entry& entry, const Snapshot& fresh);
    std::optional<RecordUpdate> markOutdated(Entry& entry);
    // Ставят событие в очередь Executor.
    void announce(std::function<void(const WorkspaceEvents&)> event);
    void announceUpdate(const RecordKey& key, std::optional<RecordUpdate> update);

    // Сообщает серверу, что здесь открыли, закрыли и удалили из отложенного, и узнаёт, что сделали
    // на других устройствах (D-095). Один запрос за раз: изменения, которые случились до ответа,
    // уходят следующим. Связи нет - это сделает restore.
    void shareForms();
    // Сам запрос. answered зовётся, если ответ пришёл.
    void sendForms(std::function<void()> answered);
    // Приводит отложенное и открытое здесь к спискам сервера.
    void takeWorkspace(protocol::WorkspaceState state);
    void takeForms(const std::vector<protocol::Form>& forms);
    void takeLists(const std::vector<protocol::Form>& forms);
    // Считает открытое, которое сервер не принял: форм у пользователя уже предел.
    void countUnshared(std::size_t accepted);
    void announceForm(const RecordKey& key, FormUpdate update);
    // Запись только что открыли здесь: открыть её и на остальных устройствах.
    void shareOpened(Entry& entry);
    // Убирает запись из открытых вместе с черновиком.
    void forget(const RecordKey& key);
    // То же и на остальных устройствах.
    void leave(const RecordKey& key);

    // Запрашивает представления частями, начиная с записи loaded.first, и дополняет loaded.second.
    void loadPresentations(std::shared_ptr<const std::vector<protocol::RecordRef>> records,
                           std::pair<std::size_t, Presentations> loaded,
                           Callback<Presentations> done);

    // Отложенное из postponed_. WorkspaceError, если его там нет.
    const protocol::Postponed& findPostponed(const kernel::Uuid& id) const;
    // У записи бывает одно отложенное: item заменяет прежнее.
    void takePostponed(const protocol::Postponed& item);
    // WorkspaceError, если запись открыта и в ней есть правки или она ждёт сервера.
    void requireUnedited(const RecordKey& key) const;

    // Открывает записи, черновики которых остались от прошлых запусков.
    void recoverDrafts();
    void recoverDraft(const kernel::Uuid& file, const std::optional<protocol::Draft>& draft);
    // Правки записи изменились: черновик будет записан через секунду.
    void scheduleDraft(Entry& entry);
    // Приводит файл черновика к правкам записи. Без правок файла нет.
    void writeDraft(Entry& entry);
    void writeChangedDrafts();
    void failDrafts(const std::string& reason);

    // WorkspaceError, если запись не открыта; idle - ещё и если она ждёт сервера, editable - и если
    // ждёт выбора.
    const Entry& entry(const RecordKey& key) const;
    Entry& entry(const RecordKey& key);
    Entry& idle(const RecordKey& key);
    Entry& editable(const RecordKey& key);

    // Запрашивает свежий снимок: он берётся из кэша, если на сервере та же версия.
    void load(const RecordKey& key, Callback<Snapshot> done);
    std::vector<Difference> takeVersion(Entry& entry, const Snapshot& theirs,
                                        ConflictAction action) const;
    // Накладывает выбранное. Выбрано всё - заканчивает выбор.
    void applyMerge(Entry& entry, Merge merge) const;

    const ServerAddress address_;
    const std::string infobase_;
    const SchemaOf schemaOf_;
    kernel::Schema schema_ = kernel::SchemaBuilder().build();
    // Отпечаток schema_. Пусто - базу ещё не открывали.
    std::string fingerprint_;
    const std::filesystem::path draftsFolder_;
    const Executor executor_;
    // Общие с задачами: событие может уничтожить рабочее место.
    const std::shared_ptr<const WorkspaceEvents> events_;
    const ConnectionTimeouts timeouts_;
    const std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    Link link_ = Link::SignedOut;
    // Только в памяти (D-093).
    std::string login_;
    std::string password_;
    // Ответ на login. Пусто, если рабочее место подключается само.
    Callback<User> greeting_;
    // Нет до первого входа.
    std::optional<User> user_;
    // Номер открытия базы.
    std::optional<kernel::Uuid> opening_;
    // Перед следующей попыткой.
    std::chrono::milliseconds pause_;
    // Сколько запросов restore ещё без ответа.
    std::size_t restoring_ = 0;

    // Запросы без ответа в порядке отправки.
    std::map<std::uint64_t, std::function<void()>> requests_;
    std::uint64_t lastRequest_ = 0;
    // Набор subscribe и Record открытых записей.
    std::set<std::string> watched_;
    std::set<std::string> followed_;
    // Самая новая версия из уведомлений. Только у открытых записей и у тех, что открываются.
    std::map<RecordKey, std::int64_t> heard_;

    // Открыто у пользователя, но не здесь.
    std::vector<RecordKey> elsewhere_;
    // Закрыто здесь, а сервер этого ещё не подтвердил.
    std::set<RecordKey> closed_;
    // Открытые списки и те, которые открыли и закрыли здесь, а сервер этого ещё не подтвердил.
    std::vector<std::string> lists_;
    std::set<std::string> openedLists_;
    std::set<std::string> closedLists_;
    std::vector<protocol::Postponed> postponed_;
    // Удалено здесь из отложенного, а сервер этого ещё не подтвердил.
    std::set<kernel::Uuid> dropped_;
    // Сколько открытого есть только здесь из-за предела форм.
    std::size_t unshared_ = 0;
    // Запрос shareForms в пути.
    bool sharing_ = false;
    // Пока он в пути, здесь или на другом устройстве что-то ещё открыли или закрыли.
    bool shareAgain_ = false;

    // Снимки всего, что получено за время работы. На диск не попадают (D-092).
    std::map<RecordKey, Snapshot> cache_;
    std::vector<Entry> entries_;
    // Нет до первого входа: ключ приходит с сервера.
    std::unique_ptr<DraftStore> drafts_;
    std::unique_ptr<DelayedTask> draftsTimer_;
    RecoveredDrafts recovered_;
    bool draftsFailed_ = false;
    // Байты прежних соединений.
    Traffic past_;
    // Последним: его уничтожают первым, и ответы больше не приходят. Пусто, пока нужен login.
    std::unique_ptr<AsyncConnection> connection_;
};

} // namespace platform::client
