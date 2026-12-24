# Этап 4 · Подзадача 4 — Восстановление связи

## Цель

После обрыва `Workspace` сам подключается, повторяет пакет, на который не было ответа, и сверяет открытые записи. Пока связь есть, открытые записи следуют за сервером: без своих правок обновляются, со своими — помечаются.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- `client/include/platform/client/AsyncConnection.hpp` — соединение, которое не ждёт. Ответы и события приходят задачами через `Executor`, ответы — в порядке запросов. После потери связи каждый запрос получает `ConnectionError`, затем один раз приходит `closed`; объект больше не подключается, нужен новый. Уничтожить его можно и из его собственных ответов и событий.
- `client/include/platform/client/Workspace.hpp` — открытые записи, кэш, сохранение, три действия при конфликте. Сейчас держит одно соединение и после обрыва бесполезен.
- `client/src/Console.cpp` — консоль над `Workspace`. При потере связи завершается с кодом 1.
- Сервер ищет `Commit` в журнале по id пакета: повтор с тем же id не применяется второй раз и получает прежний ответ (`server/src/CommitChanges.cpp`).
- `Notify` приходит тем, кто подписан на Record записи, кроме автора изменения. Изменения, сохранённые без связи, в него не попадают.
- `server/src/InfobaseManager.hpp`, `OpenInfobase` — открытая база. Объект создаётся при каждом открытии, в том числе после потери связи с PostgreSQL.

## Зависимости

4.1–4.3 завершены, код закоммичен.

## Решения, под которые написана задача

- **D-093.** Порядок после подключения: вход → подписка → повтор пакета без ответа с тем же id → сверка открытых записей → работа. Паузы между попытками растут до 30 секунд. Пароль — только в памяти. Ответ на `Handshake` несёт случайный номер открытия базы: номер прежний — сверяются версии, другой — записи читаются целиком.
- **D-046.** Id пакета создаёт клиент, повтор с тем же id сохраняется один раз.
- **D-085.** Сначала подписка, потом сверка. Версия не новее известной — не новость.
- **D-094.** Запись со своими правками сама не меняется: решает пользователь.

## Что сделать

### Шаг 1. Номер открытия базы

- `protocol/proto/platform/protocol/envelope.proto`: в `HandshakeAccepted` — поле `bytes opening = 1`, 16 байт.
- `OpenInfobase` — `const kernel::Uuid& opening()`: `Uuid::generateV7()` при создании объекта, нигде не хранится. `Session::handshake` кладёт его в ответ.
- `readHandshakeAccepted` в `client/src/Requests.hpp` возвращает `kernel::Uuid`. `AsyncConnection::openInfobase` отдаёт его в `Callback<kernel::Uuid>`. `ServerConnection` номер не использует.

### Шаг 2. `AsyncConnection`

- `Result<T>` и `Result<void>` — метод `const std::exception_ptr& failure() const noexcept`, `nullptr`, если ответ есть.
- `ConnectionTimeouts::pause`, по умолчанию 0: пауза перед подключением на таймере сетевого потока. Запросы в это время уже принимаются. Уничтожение объекта паузу прерывает: `fail` отменяет таймер.

### Шаг 3. Заголовок `client/include/platform/client/Workspace.hpp`

Содержимое целиком:

```cpp
#pragma once

#include <platform/client/AsyncConnection.hpp>
#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordEdits.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace platform::client {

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

struct RecordKey {
    std::string record;
    kernel::Uuid id;

    friend auto operator<=>(const RecordKey&, const RecordKey&) = default;
};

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

// Приходят отдельными задачами Executor, поэтому из них можно вызывать всё, в том числе уничтожить
// рабочее место.
struct WorkspaceEvents {
    // Записи из subscribe, которые сохранили другие (D-085). Сохранённое, пока связи не было, сюда
    // не попадает: после restored своё нужно перечитать.
    std::function<void(const std::vector<protocol::ChangedRecord>&)> changed = {};
    // Открытую запись изменили на сервере.
    std::function<void(const RecordKey&, RecordUpdate)> updated = {};
    // Связи нет, reason - текст для пользователя. Рабочее место подключается заново само. Приходит
    // при обрыве и после каждой неудачной попытки.
    std::function<void(const std::string& reason)> lost = {};
    // Связь снова есть, пакеты без ответа повторены, открытые записи сверены.
    std::function<void()> restored = {};
    // Связи нет, и само рабочее место больше не подключается: пароль не подошёл или у сервера
    // другая версия. Правки на месте, продолжить можно через login.
    std::function<void(const ServerError&)> refused = {};
};

// Рабочее место пользователя в одной информационной базе (D-096): открытые записи, их правки,
// сохранение, конфликты и кэш в памяти. Окна и консоль работают с записями только через него.
//
// После обрыва подключается само (D-093): правки остаются, запросы без ответа повторяются, их
// Callback приходит уже после подключения. Новые запросы к серверу, пока связи нет, бросают
// WorkspaceError; править, закрывать и создавать записи можно.
//
// Вызовы не ждут сервера. Правила те же, что у AsyncConnection: всё в одном потоке, каждый Callback
// вызывается ровно один раз, пока жив объект, уничтожить объект можно и из него. Методы с key
// бросают WorkspaceError, если запись не открыта; тогда Callback не вызывается.
class Workspace {
public:
    // Подключается только login.
    Workspace(ServerAddress address, std::string infobase, kernel::Schema schema, Executor executor,
              WorkspaceEvents events, ConnectionTimeouts timeouts = {});
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;
    ~Workspace();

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
    // О каких Record сообщать в events.changed. Заменяет прежний набор. За открытыми записями
    // рабочее место следит само. KernelError, если такого Record нет.
    void subscribe(const std::vector<std::string>& records, Callback<void> done);

    // Открытые записи в том порядке, в котором их открыли.
    std::vector<RecordKey> opened() const;
    // Ссылка действительна до следующего вызова не-const метода и до следующей задачи Executor.
    const kernel::Record& record(const RecordKey& key) const;
    // Есть что терять при закрытии: несохранённые правки или незаконченный выбор.
    bool isModified(const RecordKey& key) const;
    // У записи есть правки, а на сервере она уже другая: сохранить нельзя, дальше resolve.
    bool isOutdated(const RecordKey& key) const;

    // Новая запись, сразу открытая. KernelError, если такого Record нет.
    RecordKey create(const std::string& record);
    // Открывает запись. Версия из кэша сверяется с сервером, и целиком запись приходит, только если
    // её там изменили. Уже открытая запись без правок становится свежей, с правками - остаётся как
    // есть, но может стать isOutdated. Нет записи - RecordMissing. KernelError, если такого Record
    // нет.
    //
    // Пока запись открыта, изменения с сервера приходят сами, о них сообщает events.updated.
    void open(const RecordKey& key, Callback<void> done);
    // Несохранённое пропадает, спрашивает об этом вызывающий. Нельзя, пока запись ждёт сервера.
    void close(const RecordKey& key);

    // Меняет запись. Правка делается в копии: после исключения из change запись прежняя.
    // WorkspaceError, пока запись ждёт ответа сервера (D-096) или выбора правок. Сам change методов
    // Workspace не вызывает.
    void edit(const RecordKey& key, const std::function<void(kernel::Record&)>& change);
    // Сохраняет запись. Нельзя тогда же, когда нельзя править, и если запись isOutdated. Связь
    // оборвалась до ответа - пакет повторяется с тем же id и сохраняется один раз (D-046). После
    // отказа правки на месте:
    // CommitConflict - запись уже изменили, дальше resolve; остальные - как у
    // ServerConnection::commit. Запись больше предельного размера сообщения - сразу
    // protocol::ProtocolError.
    void save(const RecordKey& key, Callback<protocol::SavedRecord> done);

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

private:
    using Snapshot = std::shared_ptr<const kernel::RecordSnapshot>;

    struct Merge;
    struct Entry;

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
    // Порядок D-093: подписка, запросы без ответа, сверка открытых записей.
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

    // Отправляет запрос и хранит его до ответа: после обрыва он уйдёт ещё раз. send получает
    // Callback и отправляет с ним запрос через connection_. WorkspaceError, если связи нет.
    template <typename T>
    void request(std::function<void(Callback<T>)> send, Callback<T> done);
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
    const kernel::Schema schema_;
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

    // Снимки всего, что получено за время работы. На диск не попадают (D-092).
    std::map<RecordKey, Snapshot> cache_;
    std::vector<Entry> entries_;
    // Байты прежних соединений.
    Traffic past_;
    // Последним: его уничтожают первым, и ответы больше не приходят. Пусто, пока нужен login.
    std::unique_ptr<AsyncConnection> connection_;
};

} // namespace platform::client
```

### Шаг 4. `client/src/Workspace.cpp`

1. **Запрос до ответа.** `request` хранит в `requests_` функцию, которая отправляет запрос. Ответ — удалить её и вызвать `done`. `ConnectionError` или отказ `InfobaseUnavailable` — ответа нет: функция остаётся, `done` не вызывается. Поэтому `open`, `save` и `resolve` переживают обрыв, а `busy` держится до настоящего ответа. Первая отправка — до записи в `requests_`: она может бросить `ProtocolError`. Пакет вместе с id создаётся один раз, вне этой функции.
2. **`connect`.** Новый `AsyncConnection` с паузой, `openInfobase`, `login`. Другой номер открытия — очистить кэш и `heard_`: тогда `load` попросит записи целиком.
3. **`restore`.** Подписка, все `requests_` по порядку, `check` каждой открытой записи — всё сразу, не дожидаясь ответов: сервер отвечает по порядку. Сверяются записи со снимком `base` и новые, чей пакет в пути. Когда ответы на подписку и сверку пришли — `Online`, пауза снова 1 секунда, ответ на `login` или событие `restored`.
4. **`lose`.** Если ждёт `login` — отказ ему, само рабочее место не подключается. Иначе событие `lost` и `connect` с паузой 1, 2, 4… до 30 секунд.
5. **`refuse`.** Ждёт `login` — отказ ему. `AuthFailed`, `VersionMismatch`, `SchemaMismatch` — остановиться, событие `refused`. Остальные отказы — как потеря связи.
6. **Другой пользователь.** После первого входа id пользователя не меняется: иначе чужие правки ушли бы от его имени.
7. **Подписка.** Уходит объединение `watched_` (набор `subscribe`) и `followed_` (Record открытых записей). `open` подписывается до чтения. `events.changed` получает только `watched_`.
8. **`hear` и `settle`.** Версию из уведомления запомнить в `heard_`, если запись открыта или открывается. `settle`: запись не `busy`, а слышали о версии новее — без правок загрузить, с правками пометить. Вызывать после уведомления, `open`, `save`, `resolve` и `edit`: уведомление могло прийти, пока запись ждала ответа.
9. **`takeFresh`.** Снимки сравниваются целиком, а не по версии. Совпали — пометка снимается. Различаются: без правок — замена, с правками или незаконченным выбором — пометка.
10. **`save` помеченной записи** — сразу `WorkspaceError`: после восстановления копии версия может совпасть, и сервер конфликта не увидел бы.
11. **События** — отдельными задачами `Executor`, а не вызовом из середины метода: обработчик может уничтожить рабочее место. `updated` о записи, которую успели закрыть, не приходит.

### Шаг 5. Консоль

- Команда, набранная без связи, ждёт подключения и выполняется. `quit` работает сразу.
- `readLine`: строку читает отдельный поток, а главный в это время выполняет задачи очереди. Так связь восстанавливается, пока пользователь набирает команду. Сообщение посреди набора печатается с новой строки, приглашение повторяется.
- Сообщения:
  - «ПРИЧИНА. Подключаюсь снова» — один раз, пока причина не изменилась;
  - «Связь восстановлена»;
  - «Обновлено с сервера: …»;
  - «Запись изменили на сервере, ваши изменения на месте: …»;
  - «Записи больше нет в базе: …».
- `refused` — `ConnectionError` из `execute`, код выхода 1. Если это случилось за приглашением, напечатать причину и «Нажмите Enter, чтобы выйти».
- Конфликт печатается одинаково, узнали о нём из уведомления или из отказа сервера: «Не сохранено: запись уже изменили, у вас версия 1.» и строка с тремя командами.
- В состоянии записи — «на сервере уже другая», если она помечена.

### Шаг 6. Помощники тестов

- `server/tests/RunningServer.hpp`: последний параметр — `std::shared_ptr<const TestCertificate>`, по умолчанию новый; метод `certificate()`. Перезапущенному серверу передают прежний.
- `server/tests/TestProxy.hpp`, новый файл. Содержимое целиком:

```cpp
#pragma once

#include <platform/client/ConnectionTypes.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/buffer.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/write.hpp>
#include <boost/system/error_code.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

namespace platform::server::test {

// Посредник между клиентом и сервером на 127.0.0.1: рвёт связь тогда, когда это нужно тесту, и
// сохраняет клиенту адрес, когда сервер перезапущен на другом порту.
class TestProxy {
public:
    explicit TestProxy(std::uint16_t server) : server_(server) {
        boost::asio::co_spawn(context_, serve(), boost::asio::detached);
        thread_ = std::thread([this] { context_.run(); });
    }
    TestProxy(const TestProxy&) = delete;
    TestProxy& operator=(const TestProxy&) = delete;
    ~TestProxy() {
        context_.stop();
        thread_.join();
    }

    // Адрес server, но через посредника.
    client::ServerAddress address(client::ServerAddress server) const {
        server.port = port_;
        return server;
    }

    // Следующие вызовы действуют по порядку, но не сразу.

    // Куда направлять новые соединения.
    void connectTo(std::uint16_t server) {
        boost::asio::post(context_, [this, server] { server_ = server; });
    }
    // Ответы сервера пропадают, пока не вызван cut.
    void dropReplies() {
        boost::asio::post(context_, [this] { dropping_ = true; });
    }
    // Рвёт все соединения. Новые работают как обычно.
    void cut() {
        boost::asio::post(context_, [this] {
            for (const std::shared_ptr<Link>& link : links_) {
                link->close();
            }
            links_.clear();
            dropping_ = false;
        });
    }

private:
    using Tcp = boost::asio::ip::tcp;

    struct Link {
        explicit Link(Tcp::socket accepted)
            : client(std::move(accepted)), server(client.get_executor()) {}

        void close() {
            boost::system::error_code ignored;
            client.close(ignored);
            server.close(ignored);
        }

        Tcp::socket client;
        Tcp::socket server;
    };

    static Tcp::endpoint local(std::uint16_t port) {
        return {boost::asio::ip::make_address("127.0.0.1"), port};
    }

    boost::asio::awaitable<void> serve() {
        for (;;) {
            Tcp::socket accepted = co_await acceptor_.async_accept(boost::asio::use_awaitable);
            const auto link = std::make_shared<Link>(std::move(accepted));
            boost::system::error_code refused;
            co_await link->server.async_connect(
                local(server_), boost::asio::redirect_error(boost::asio::use_awaitable, refused));
            if (refused) {
                // Сервер остановлен: клиент увидит закрытое соединение.
                continue;
            }
            links_.push_back(link);
            boost::asio::co_spawn(context_, forward(link, false), boost::asio::detached);
            boost::asio::co_spawn(context_, forward(link, true), boost::asio::detached);
        }
    }

    // replies - от сервера к клиенту.
    boost::asio::awaitable<void> forward(std::shared_ptr<Link> link, bool replies) {
        Tcp::socket& from = replies ? link->server : link->client;
        Tcp::socket& to = replies ? link->client : link->server;
        std::array<char, 16384> bytes{};
        try {
            for (;;) {
                const std::size_t size = co_await from.async_read_some(boost::asio::buffer(bytes),
                                                                       boost::asio::use_awaitable);
                if (!replies || !dropping_) {
                    co_await boost::asio::async_write(to, boost::asio::buffer(bytes, size),
                                                      boost::asio::use_awaitable);
                }
            }
        } catch (const std::exception&) {
            // Одна из сторон закрыла соединение.
            link->close();
        }
    }

    boost::asio::io_context context_{1};
    Tcp::acceptor acceptor_{context_, local(0)};
    const std::uint16_t port_ = acceptor_.local_endpoint().port();
    // Остальное меняет только thread_.
    std::uint16_t server_;
    bool dropping_ = false;
    std::vector<std::shared_ptr<Link>> links_;
    std::thread thread_;
};

} // namespace platform::server::test
```

- `server/tests/CMakeLists.txt`: `ConsoleClientTest.cpp` и `WorkspaceTest.cpp` добавить в `platform_asio_sources`.

## Тесты

1. **`InfobaseTest.WorkspaceRestoresConnection`**, новый, в `server/tests/WorkspaceTest.cpp`. Клиент подключён через `TestProxy`. Части:
   - запись без правок обновляется сама, с правками помечается, `save` помеченной невозможен, после `Carry` сохраняется;
   - ответ на пакет пропал, связь порвана: запись сохранена один раз, конфликта с самим собой нет;
   - сервер перезапущен посреди правки, а у двух записей под прежней версией другие данные: правка нетронутой записи сохраняется, изменённая с правкой помечена, без правки обновлена;
   - пароль сменили: `refused`, `login` со старым паролем отказан, с новым работа продолжается, правки на месте.
2. **`InfobaseTest.ConsoleClientsEditSameRecord`** — второй клиент подключён через `TestProxy`; связь рвётся перед `save`, команда всё равно сохраняет. Второй клиент правит запись раньше, чем её сохранит первый: иначе она обновится сама и конфликта не будет.
3. **`InfobaseTest.AsyncClientWorks`** — номер открытия у двух соединений одинаковый.

Тестов станет на 1 больше.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля классов — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- Публичные заголовки клиента не подключают Boost.Asio.
- Черновиков, списка форм на сервере и окна подключения в задаче нет: это 4.5, 4.6 и этап 7.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `kernel/`, `storage/`, `modules/`, `cmake/`, `.github/`. В `server/src/` — только `InfobaseManager.hpp` и `network/Session.cpp`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
export PLATFORM_TEST_POSTGRES="host=/var/run/postgresql"
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake --preset tsan && cmake --build --preset tsan
setarch "$(uname -m)" -R ctest --preset tsan -R 'InfobaseTest|AsyncConnection|ConnectionPool|NetworkServer|LoginAttempts'
```

Без `PLATFORM_TEST_POSTGRES` тесты с базой пропускаются молча. Сборка без предупреждений, все тесты проходят, `tsan` не находит гонок.

## Отчёт

Сохранить в `reports/stage-4/04-reconnect.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — что проверяет каждый, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
