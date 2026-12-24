# Этап 4 · Подзадача 3 — Рабочее место клиента

## Цель

Над соединением `AsyncConnection` появляется `Workspace` — рабочее место пользователя: несколько открытых записей, кэш в памяти, сохранение и три действия при конфликте. Консоль работает через него.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- `client/include/platform/client/AsyncConnection.hpp` — соединение, которое не ждёт: `openInfobase`, `login`, `fetch`, `commit`, `subscribe`. Ответы (`Callback<T>` получает `Result<T>`) и события приходят задачами через `Executor` в поток вызывающего. После уничтожения объекта не приходит ничего.
- `client/include/platform/client/TaskQueue.hpp` — простая очередь задач для консоли и тестов.
- `Fetch` несёт версию, которую клиент уже знает. Ответ: «актуально», новый снимок или «записи нет». «Записи нет» и «нет права её читать» сервер не различает.
- `Commit` записи другой версии даёт `CommitConflict`. Сервер ничего не сливает.
- `kernel::compareEdits` по исходному снимку, правкам и новой версии отдаёт список `RecordEdit`, у совпавших правок `clash = true`. `kernel::applyEdits` накладывает любую часть этого списка на новую версию.
- `client/src/Console.cpp` — диалог с одной записью поверх `ServerConnection`, который ждёт каждого ответа.

## Зависимости

4.1 и 4.2 завершены, код закоммичен.

## Решения, под которые написана задача

- **D-096.** `Workspace` держит открытые записи, кэш, правки, сохранение и конфликт. Окна и консоль работают с записями только через него. Пока пакет в пути, запись закрыта для правки.
- **D-094.** При конфликте три действия: «Перенести мои правки», «Сравнить», «Открыть заново». Пока пользователь не выбрал, сохранить нельзя. Текст конфликта — «запись уже изменили», без «другой пользователь».
- **D-092.** Полученные записи — только в памяти, на диск не пишутся.

## Что сделать

### Шаг 1. Очередь

В `TaskQueue` добавить `Executor executor()` — функцию «поставь задачу в эту очередь». В том же заголовке — шаблон, на котором держатся консоль и тесты:

```cpp
// Ждёт ответа. request получает Callback<T> и отправляет с ним запрос, а задачи очереди выполняются
// до ответа. Возвращает ответ или бросает его исключение. За сроком следит соединение.
template <typename T, typename Request> T waitReply(TaskQueue& queue, const Request& request);
```

Ответ хранить в `std::shared_ptr`, который держит и `Callback`: исключение чужой задачи не должно оставить висячую ссылку. Из `server/tests/AsyncConnectionTest.cpp` убрать свои `runIn` и `wait`: они делают то же самое.

### Шаг 2. Заголовок `client/include/platform/client/Workspace.hpp`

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

#include <compare>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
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

// Рабочее место пользователя в одной информационной базе (D-096): открытые записи, их правки,
// сохранение, конфликты и кэш в памяти. Окна и консоль работают с записями только через него.
//
// Вызовы не ждут сервера. Правила те же, что у AsyncConnection: всё в одном потоке, каждый Callback
// вызывается ровно один раз, пока жив объект, уничтожить объект можно и из него. Методы с key
// бросают WorkspaceError, если запись не открыта; тогда Callback не вызывается.
class Workspace {
public:
    // Начинает подключаться. Не удалось или связь потеряна - events.closed, дальше нужен новый
    // объект.
    Workspace(ServerAddress address, std::string infobase, kernel::Schema schema, Executor executor,
              ConnectionEvents events, ConnectionTimeouts timeouts = {});
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;
    ~Workspace();

    const kernel::Schema& schema() const noexcept { return schema_; }
    Traffic traffic() const noexcept { return connection_.traffic(); }

    // Выбирает базу и входит. Один раз и до остальных запросов.
    void login(const std::string& login, const std::string& password, Callback<User> done);
    // Как у AsyncConnection. Открытые записи от уведомлений не меняются.
    void subscribe(const std::vector<std::string>& records, Callback<void> done);

    // Открытые записи в том порядке, в котором их открыли.
    std::vector<RecordKey> opened() const;
    // Ссылка действительна до следующего вызова не-const метода и до следующей задачи Executor.
    const kernel::Record& record(const RecordKey& key) const;
    // Есть что терять при закрытии: несохранённые правки или незаконченный выбор.
    bool isModified(const RecordKey& key) const;

    // Новая запись, сразу открытая. KernelError, если такого Record нет.
    RecordKey create(const std::string& record);
    // Открывает запись. Версия из кэша сверяется с сервером, и целиком запись приходит, только если
    // её там изменили. Уже открытая запись без правок становится свежей, с правками - остаётся как
    // есть. Нет записи - RecordMissing. KernelError, если такого Record нет.
    void open(const RecordKey& key, Callback<void> done);
    // Несохранённое пропадает, спрашивает об этом вызывающий. Нельзя, пока запись ждёт сервера.
    void close(const RecordKey& key);

    // Меняет запись. Правка делается в копии: после исключения из change запись прежняя.
    // WorkspaceError, пока запись ждёт ответа сервера (D-096) или выбора правок. Сам change методов
    // Workspace не вызывает.
    void edit(const RecordKey& key, const std::function<void(kernel::Record&)>& change);
    // Сохраняет запись. Нельзя тогда же, когда нельзя править. После отказа правки на месте:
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

    // WorkspaceError, если запись не открыта; idle - ещё и если она ждёт сервера, editable - и если
    // ждёт выбора.
    const Entry& entry(const RecordKey& key) const;
    Entry& entry(const RecordKey& key);
    Entry& idle(const RecordKey& key);
    Entry& editable(const RecordKey& key);

    // Свежий снимок: из кэша, если на сервере та же версия.
    void load(const RecordKey& key, Callback<Snapshot> done);
    std::vector<Difference> takeVersion(Entry& entry, const Snapshot& theirs,
                                        ConflictAction action) const;
    // Накладывает выбранное. Выбрано всё - заканчивает выбор.
    void applyMerge(Entry& entry, Merge merge) const;

    const std::string infobase_;
    const kernel::Schema schema_;
    // Снимки всего, что получено за время работы. На диск не попадают (D-092).
    std::map<RecordKey, Snapshot> cache_;
    std::vector<Entry> entries_;
    // Последним: его уничтожают первым, и ответы больше не приходят.
    AsyncConnection connection_;
};

} // namespace platform::client
```

### Шаг 3. `client/src/Workspace.cpp`

У открытой записи (`Entry`) — ключ, `Record`, снимок `base`, относительно которого сделаны правки, признак `busy` и незаконченный выбор `Merge`: исходный снимок, все правки пользователя, снимок с сервера и список `Difference`.

1. **`load`** — единственное место, где вызывается `fetch`. Отправляет версию из кэша. «Актуально» — снимок, который был известен при отправке: сервер отвечает по порядку, новее его нет. «Записи нет» — убрать из кэша, `RecordMissing`. `open` и `resolve` работают через `load`.
2. **`open`.** Ответ пришёл, а запись уже открыта: без правок — заменить свежей, с правками, с выбором или `busy` — не трогать.
3. **`edit`.** Копия, правка, замена: ошибка посреди правки не оставляет её половину.
4. **`save`.** Пакет из одной записи, id пакета — `Uuid::generateV7()`. `busy` — после `commit`: он может сразу бросить `ProtocolError`. После ответа с отметкой — `acceptChanges`, новый `base` и снимок в кэш. После отказа правки остаются.
5. **`resolve`.** `busy` на время запроса, поэтому `close` и `edit` в это время невозможны, и в ответе запись точно есть.
   - `Reload` — запись из снимка, выбор сброшен.
   - `Carry` и `Compare` — `compareEdits`. У `Carry` правки без `clash` сразу `Mine`, остальное `Undecided`; у `Compare` всё `Undecided`.
   - Если выбор уже начат, сравнивать **исходный снимок и правки из него**, а не текущую запись: в ней только часть правок.
6. **Наложение выбранного.** Запись — `applyEdits(theirs, все Mine)`, заново после каждого `choose`. Нет `Undecided` — `base = theirs`, выбор закончен.
7. **Порядок в ответах.** Сначала состояние, потом `done`: в `done` объект могут уничтожить, после него к полям не обращаться. Исключение из обработки ответа попадает в `Result`, а не в очередь задач.

### Шаг 4. Консоль

`Console` держит `TaskQueue`, `Workspace` и ключ текущей записи. Прежние команды и их вывод не меняются, кроме конфликта. Новое:

| Команда | Что делает |
|---|---|
| `opened` | Номера и состояние открытых записей, текущая со звёздочкой |
| `use НОМЕР` | Сделать запись текущей и показать |
| `close [yes]` | Закрыть текущую. С несохранёнными изменениями — только с `yes`. Текущей становится последняя из открытых |
| `carry`, `compare` | Действия при конфликте: печатают правки с номерами, обоими значениями и тем, что выбрано |
| `mine НОМЕР`, `theirs НОМЕР` | Выбор |
| `reload [yes]` | Открыть заново, `yes` — как у `close` |

- Конфликт: «Не сохранено: запись уже изменили, у вас версия 1, в базе 2.» и строка с тремя командами. Тот же смысл — в тексте `CommitConflict`.
- `watch` ждёт на очереди. `Ping` больше не нужен: его шлёт соединение.
- Потеря связи посреди команды по-прежнему завершает программу: повторное подключение — 4.4.

### Шаг 5. Сборка

`client/CMakeLists.txt` — `Workspace.hpp` и `Workspace.cpp` в `platform_client_core`; `server/tests/CMakeLists.txt` — `WorkspaceTest.cpp`.

## Тесты

1. **`InfobaseTest.WorkspaceResolvesConflicts`**, новый файл `server/tests/WorkspaceTest.cpp`, нужен PostgreSQL. Два рабочих места. Части: повторное открытие записи в 20 КБ принимает меньше 2 КБ, а изменённая на сервере приходит свежей; пока сохранение в пути, `edit` и `close` невозможны; перенос с одним совпадением, повторный `Carry` посреди выбора не теряет правок; `Compare`; `Reload`; записи нет и запись новая.
2. **`InfobaseTest.ConsoleClientsEditSameRecord`** — дополнить: второй клиент после конфликта переносит правку, выбирает своё значение и сохраняет; `opened`, `use`, `close`, `reload` с подтверждением.

Правила совпадения правок здесь не проверять: их проверяет `RecordEditsTest`. Тестов станет на 1 больше.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля классов — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- Протокол, сервер и `kernel` не меняются. `ServerConnection` остаётся для тестов сервера и команды `server-info`.
- Повторного подключения, сверки открытых записей по уведомлениям, черновиков и списка форм на сервере в задаче нет: это 4.4–4.6.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `kernel/`, `protocol/`, `storage/`, `modules/`, `server/src/`, `cmake/`, `.github/`.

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

Сохранить в `reports/stage-4/03-workspace.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — что проверяет каждый, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
