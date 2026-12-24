# Этап 4 · Подзадача 2 — Сетевой поток клиента

## Цель

В клиентской библиотеке появляется `AsyncConnection` — соединение, которое никого не заставляет ждать. Сеть работает в своём потоке, ответы и уведомления приходят в поток вызывающего. Обрыв связи замечается и без действий пользователя. Байты соединения считаются.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- Клиент и сервер обмениваются сообщениями `protocol::v1::Envelope` поверх TCP + TLS. Кадр читает и пишет `protocol::MessageChannel`: `read`, `write`, `expiresAfter`, `cancelDeadline`, `expired`, `close`. Канал работает в одном потоке — том, где крутится его `io_context`. Следующий `write` — только после завершения предыдущего.
- Номер запроса выбирает клиент, ответ несёт тот же номер. Сервер обрабатывает запросы одного соединения **по одному и отвечает по порядку**. Сообщение по почину сервера — `Notify`, у него номер 0.
- `client/src/ServerConnection.cpp` — готовое соединение, где каждый вызов ждёт ответа. На нём держатся тесты сервера и консоль. Его поведение не меняется.
- После входа сервер закрывает соединение, если клиент 60 минут ничего не присылал. Уведомления, которые сервер шлёт сам, этот срок не продлевают.

## Зависимости

4.0 и 4.1 завершены, код закоммичен.

## Решения, под которые написана задача

- **D-096.** У соединения свой сетевой поток, вызовы не ждут. Вызывающий передаёт библиотеке функцию «выполни это у себя»: у окон это очередь Qt, у консоли и тестов — своя простая очередь. Прежний `ServerConnection` остаётся, перевод сообщений у них общий.
- **D-093.** Если 20 секунд нет ответов, клиент шлёт `Ping` и ждёт ответа 10 секунд. Повторное подключение — подзадача 4.4.
- **D-071.** Клиент другой версии не работает: перед `Handshake` он сверяет `ServerInfo`.

## Что сделать

### Шаг 1. Вынести общее из `ServerConnection`

1. `client/include/platform/client/ConnectionTypes.hpp` и `client/src/ConnectionTypes.cpp`: перенести без изменений `ServerAddress`, `ConnectionError`, `ServerError`, `CommitConflict`, `CommitInvalid`, `ServerInfo`, `User`. `ServerConnection.hpp` подключает этот заголовок.
2. `client/src/Connect.hpp` и `Connect.cpp`: создание канала, поиск имени, подключение с рукопожатием TLS, текст ошибки связи.

```cpp
#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/protocol/MessageChannel.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>

#include <exception>
#include <memory>
#include <string>

// Подключение к серверу, общее для ServerConnection и AsyncConnection.
namespace platform::client {

// Канал, который ещё не подключён, и доверенные сертификаты для него. ConnectionError, если файл
// сертификатов не читается. tls должен жить дольше канала.
std::unique_ptr<protocol::MessageChannel> createChannel(boost::asio::io_context& context,
                                                        boost::asio::ssl::context& tls,
                                                        const ServerAddress& address);

// Поиск имени прервать нельзя: пока система его ищет, срок канала не действует.
boost::asio::awaitable<boost::asio::ip::tcp::resolver::results_type>
resolveServer(ServerAddress address);

// Подключается и проверяет сертификат.
boost::asio::awaitable<void>
connectChannel(protocol::MessageChannel& channel,
               boost::asio::ip::tcp::resolver::results_type endpoints);

// Текст для пользователя: почему нет связи. expired - соединение закрыто по сроку.
std::string describeFailure(const ServerAddress& address, const std::exception& error,
                            bool expired);

} // namespace platform::client
```

3. `client/src/Requests.hpp` и `Requests.cpp`: сборка запросов и разбор ответов. Код берётся из методов `ServerConnection`, тексты ошибок те же.

```cpp
#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/envelope.pb.h>

#include <cstddef>
#include <string>
#include <vector>

// Запросы клиента и разбор ответов, общие для ServerConnection и AsyncConnection. Номер запроса
// ставит соединение. Ответ не на тот вопрос или с неверными данными - protocol::ProtocolError.
namespace platform::client {

// Отказ сервера - ServerError. Вызывать до разбора ответа.
void throwIfRefused(const protocol::v1::Envelope& reply);

protocol::v1::Envelope serverInfoRequest();
ServerInfo readServerInfo(const protocol::v1::Envelope& reply);
// Клиент другой версии не работает: ServerError с кодом VersionMismatch (D-071).
void requireSameVersion(const ServerInfo& server);

protocol::v1::Envelope handshakeRequest(const std::string& infobase, const kernel::Schema& schema);
void readHandshakeAccepted(const protocol::v1::Envelope& reply);

protocol::v1::Envelope authRequest(const std::string& login, const std::string& password);
User readUser(const protocol::v1::Envelope& reply);

protocol::v1::Envelope fetchRequest(const std::vector<protocol::FetchItem>& items);
// items - из того же запроса.
std::vector<protocol::FetchResult> readFetched(const protocol::v1::Envelope& reply,
                                               const std::vector<protocol::FetchItem>& items);

protocol::v1::Envelope commitRequest(const kernel::Commit& commit);
// size - число записей пакета. Пакет не сохранён - CommitConflict или CommitInvalid.
std::vector<protocol::SavedRecord> readCommitted(const protocol::v1::Envelope& reply,
                                                 std::size_t size);

protocol::v1::Envelope subscribeRequest(const std::vector<std::string>& records);
void readSubscribed(const protocol::v1::Envelope& reply);

protocol::v1::Envelope pingRequest();
void readPong(const protocol::v1::Envelope& reply);

std::vector<protocol::ChangedRecord> readNotify(const protocol::v1::Notify& notify);

} // namespace platform::client
```

4. `ServerConnection.cpp` работает через эти файлы. Его методы становятся вызовами вида `return readUser(state_->request(authRequest(login, password)));`.

### Шаг 2. Счётчики байтов в `MessageChannel`

Методы `std::uint64_t bytesSent() const noexcept` и `bytesReceived() const noexcept`. Считает сама OpenSSL: `BIO_number_written(SSL_get_wbio(...))` и `BIO_number_read(SSL_get_rbio(...))` от `stream.native_handle()`. Это зашифрованные байты вместе с TLS.

### Шаг 3. Очередь `client/include/platform/client/TaskQueue.hpp`

Содержимое целиком, реализация — в `client/src/TaskQueue.cpp`. Задача выполняется без захваченного мьютекса.

```cpp
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>

namespace platform::client {

// Очередь задач одного потока, для консоли и тестов (D-096). У окон вместо неё очередь Qt.
class TaskQueue {
public:
    TaskQueue() = default;
    TaskQueue(const TaskQueue&) = delete;
    TaskQueue& operator=(const TaskQueue&) = delete;

    // Из любого потока.
    void post(std::function<void()> task);
    // Выполняет задачи по одной в текущем потоке, пока done не вернёт true. false - очередь пуста,
    // а limit вышел. Исключение задачи уходит вызывающему, остальные задачи остаются в очереди.
    bool runUntil(const std::function<bool()>& done, std::chrono::milliseconds limit);

private:
    std::mutex mutex_;
    std::condition_variable added_;
    std::deque<std::function<void()>> tasks_;
};

} // namespace platform::client
```

### Шаг 4. Заголовок `client/include/platform/client/AsyncConnection.hpp`

Содержимое целиком:

```cpp
#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/protocol/Protocol.hpp>

#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace platform::client {

// Ответ сервера или причина, по которой его нет.
template <typename T> class Result {
public:
    explicit Result(T value) : value_(std::move(value)) {}
    explicit Result(std::exception_ptr failure) : failure_(std::move(failure)) {}

    // Отдаёт ответ, один раз. Нет ответа - бросает ServerError и его наследников, если сервер
    // отказал, или ConnectionError, если связь потеряна.
    T get() {
        if (failure_) {
            std::rethrow_exception(failure_);
        }
        return std::move(value_).value();
    }

private:
    std::optional<T> value_;
    std::exception_ptr failure_;
};

template <> class Result<void> {
public:
    Result() = default;
    explicit Result(std::exception_ptr failure) : failure_(std::move(failure)) {}

    void get() const {
        if (failure_) {
            std::rethrow_exception(failure_);
        }
    }

private:
    std::exception_ptr failure_;
};

template <typename T> using Callback = std::function<void(Result<T>)>;

// "Выполни это у себя": ставит задачу в очередь потока вызывающего. Зовётся из сетевого потока,
// поэтому сама задачу не выполняет и исключений не бросает. Порядок задач сохраняется.
using Executor = std::function<void(std::function<void()>)>;

struct ConnectionEvents {
    // Записи, которые сохранили другие (D-085). Версия не новее известной - не новость.
    std::function<void(std::vector<protocol::ChangedRecord>)> changed = {};
    // Соединения больше нет, reason - текст для пользователя. Один раз, после отказов на все
    // запросы, которые остались без ответа.
    std::function<void(const std::string& reason)> closed = {};
};

// D-093.
struct ConnectionTimeouts {
    // Подключение и ответ на запрос.
    std::chrono::milliseconds request = std::chrono::seconds(30);
    // Сколько после последнего ответа сервера ждать, прежде чем проверить связь сообщением Ping.
    std::chrono::milliseconds silence = std::chrono::seconds(20);
    // Ответ на Ping.
    std::chrono::milliseconds ping = std::chrono::seconds(10);
};

// Байты соединения вместе с TLS.
struct Traffic {
    std::uint64_t sent = 0;
    std::uint64_t received = 0;
};

// Соединение с сервером, которое никого не заставляет ждать (D-096). Сеть работает в своём
// потоке, а ответы и события приходят задачами через Executor, в поток вызывающего. Объект
// создают, вызывают и уничтожают в этом же потоке.
//
// Запросы можно отправлять, не дожидаясь подключения и прежних ответов: они уходят и получают
// ответы по порядку. Каждый Callback вызывается ровно один раз, пока жив объект. После потери связи
// объект больше не подключается: нужен новый.
class AsyncConnection {
public:
    // Начинает подключаться. Не удалось - придёт events.closed.
    AsyncConnection(ServerAddress address, Executor executor, ConnectionEvents events,
                    ConnectionTimeouts timeouts = {});
    AsyncConnection(const AsyncConnection&) = delete;
    AsyncConnection& operator=(const AsyncConnection&) = delete;
    // Закрывает соединение. После этого не придёт ничего, даже то, что уже стоит в очереди. Можно
    // из Callback и событий этого же объекта. Ждёт, только если система ещё ищет имя сервера.
    ~AsyncConnection();

    // То же, что у ServerConnection, но без ожидания. Запрос больше предельного размера сообщения -
    // сразу protocol::ProtocolError, соединение остаётся рабочим.
    //
    // Следующий запрос - после удачного ответа на openInfobase, а login - до остальных.
    void openInfobase(const std::string& name, const kernel::Schema& schema, Callback<void> done);
    void login(const std::string& login, const std::string& password, Callback<User> done);
    void fetch(std::vector<protocol::FetchItem> items,
               Callback<std::vector<protocol::FetchResult>> done);
    void commit(const kernel::Commit& commit, Callback<std::vector<protocol::SavedRecord>> done);
    void subscribe(const std::vector<std::string>& records, Callback<void> done);

    // На сейчас, с точностью до сообщения.
    Traffic traffic() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace platform::client
```

### Шаг 5. `client/src/AsyncConnection.cpp`

`State` держит `io_context`, поток и всё состояние соединения. Из потока вызывающего доступны только признак `alive`, счётчики байтов (`std::atomic`) и `asio::post` в `context`.

1. **Подключение и чтение** — одна сопрограмма `run`: `createChannel`, `resolveServer`, срок `timeouts.request`, `connectChannel`, затем чтение в цикле. Любое исключение — конец соединения. Ошибка чтения сертификатов тоже приходит событием `closed`, а не исключением конструктора.
2. **Запросы без ответа** — очередь по порядку. Ответ должен нести номер первого из них, иначе `ProtocolError` и конец соединения. Запрос уходит из очереди, только когда его ответ разобран: если ответ непонятен, запрос получает отказ вместе с остальными.
3. **Запись** — одна сопрограмма, пока есть что отправлять. Запросы, пришедшие до подключения, ждут его.
4. **Сроки.** Есть запросы без ответа — срок канала для первого из них, заново после каждого ответа: иначе второй запрос отвечал бы за медленный первый. Нет — таймер `timeouts.silence`, после него `Ping` со сроком `timeouts.ping`. Уведомления таймер **не** сбрасывают: иначе при частых уведомлениях клиент молчал бы и сервер закрыл бы соединение за простой.
5. **`openInfobase`** — два запроса: `ServerInfo`, сверка версии, `Handshake`. Второй отправляет сетевой поток, `done` вызывается один раз.
6. **Конец соединения.** Сначала `ConnectionError` каждому запросу без ответа, потом событие `closed`. Причина — первая: после закрытия канала чтение и запись дают свои ошибки. Запрос после конца сразу получает `ConnectionError`.
7. **Размер.** Запрос больше `kMaxMessageBytes` — `ProtocolError` из самого вызова, до отправки.
8. **Уничтожение.** `alive = false`, затем закрыть канал в сетевом потоке и дождаться потока. Каждая задача, отданная `Executor`, сначала проверяет `alive`: он меняется и читается только в потоке вызывающего, поэтому блокировка не нужна. `Callback` без ответа при уничтожении не вызываются и освобождаются в потоке вызывающего.
9. **Исключения между потоками.** Одно исключение нельзя делить: счётчик ссылок `std::exception_ptr` внутри libstdc++ `tsan` не видит. Исключение из `catch` отдаётся вызывающему целиком, после выхода из `catch`. Отказ каждому запросу — своё исключение.

### Шаг 6. Сборка и CI

- `client/CMakeLists.txt`: новые файлы в `platform_client_core`; `platform_asio_sources` — для `AsyncConnection.cpp`, `Connect.cpp`, `ServerConnection.cpp`.
- `server/tests/CMakeLists.txt`: `AsyncConnectionTest.cpp`, и он же в `platform_asio_sources`.
- `.github/workflows/ci.yml`: в фильтр тестов для `tsan` добавить `AsyncConnection`.

## Тесты

Новый файл `server/tests/AsyncConnectionTest.cpp`: клиенту нужен настоящий сервер, `RunningServer` лежит там же.

1. **`InfobaseTest.AsyncClientWorks`** (нужен PostgreSQL). Отказ `SchemaMismatch` не портит соединение. Вход и подписка. Сохранение и чтение отправлены подряд, ответы пришли по порядку. Срок простоя сервера 2 с, `Ping` каждые 200 мс: через 3 с соединение живо. Чужое сохранение пришло событием `changed`. Устаревшая версия — `CommitConflict`. Счётчики байтов растут.
2. **`AsyncConnection.ReportsLostServer`**. Сервер прошёл рукопожатие TLS и замолчал: без запросов — «не ответил вовремя»; с двумя запросами — два отказа, потом `closed`, и новый запрос тоже получает отказ. Подключиться нельзя: никто не слушает порт, чужой сертификат, нет файла сертификатов.
3. **`AsyncConnection.DestroyedConnectionIsSilent`**. Соединение уничтожено, когда ответ уже в очереди; когда ответа ещё нет; из своего же `Callback`.

Тестов станет на 3 больше.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля классов — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- Asio и protobuf не видны в публичных заголовках `client`: `platform::transport` подключён `PRIVATE`.
- Поведение `ServerConnection` и тексты его ошибок не меняются. Консоль остаётся на нём, на новое соединение её переведёт 4.3.
- Повторного подключения, кэша и открытых записей в задаче нет: это 4.3 и 4.4.
- Протокол и сервер не меняются.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `kernel/`, `storage/`, `modules/`, `server/src/`, `protocol/proto/`, `cmake/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake --preset tsan && cmake --build --preset tsan
setarch "$(uname -m)" -R ctest --preset tsan -R 'InfobaseTest|AsyncConnection|ConnectionPool|NetworkServer|LoginAttempts'
```

Сборка без предупреждений, все тесты проходят, `tsan` не находит гонок.

## Отчёт

Сохранить в `reports/stage-4/02-async-connection.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — что проверяет каждый, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
