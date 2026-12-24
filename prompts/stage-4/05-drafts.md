# Этап 4 · Подзадача 5 — Черновики на диске

## Цель

Несохранённые правки переживают выход из клиента и его сбой: `Workspace` сам пишет их в зашифрованные файлы, а первый вход следующего запуска открывает эти записи. Ключ хранится на сервере, поэтому без входа файлы не прочитать.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13, OpenSSL 3.0.
- `client/include/platform/client/Workspace.hpp`, `client/src/Workspace.cpp` — рабочее место: открытые записи, правки, сохранение, конфликты, восстановление связи. Запрос без ответа хранится в `requests_` и повторяется методом `restore`; пакет повторяется с тем же id, сервер сохраняет его один раз.
- `client/src/Console.cpp` — консоль над `Workspace`. Сейчас несохранённое при выходе пропадает.
- `server/src/Login.cpp` и `Session::login` в `server/src/network/Session.cpp` — вход. Запросы к базе идут через `onInfobase` в потоках базы, проверка пароля — в общих потоках.
- `storage/src/Accounts.cpp` — SQL-запросы о пользователях, `storage/src/Reorganization.cpp` — список служебных таблиц `platform__…`: недостающую создаёт `update-infobase`.
- `kernel::Record::collectChanges` отдаёт правки (`ChangeSet`), `applyChanges` накладывает их, `fromSnapshot` и `toSnapshot` — снимок. `protocol/RecordCodec.hpp` переводит их в сообщения Protobuf и обратно.

## Зависимости

4.1–4.4 завершены, код закоммичен.

## Решения, под которые написана задача

- **D-092.** Черновики шифруются AES-256-GCM. Ключ свой у каждого пользователя, лежит в `platform__draft_key`, приходит в ответе на вход, на диск клиента не пишется. Черновик пишется через секунду после правки и хранится вместе с исходным снимком. Прежние имена заменяются нынешними; о том, что применить нельзя, пользователю сообщают, молча ничего не отбрасывают. У каждой запущенной программы свой каталог под блокировкой, черновики неработающих забирает следующая.
- **D-099.** Всё, что зависит от ОС, — в отдельном файле.
- **D-093, D-046.** Пакет, на который нет ответа, повторяется с тем же id, в том числе после перезапуска программы.
- **D-094.** Если запись на сервере уже другая, решает пользователь: она помечается `isOutdated`.
- **D-051.** Прежние имена Record, полей и частей перечислены в описании (`previousNames`).

## Что сделать

### Шаг 1. Протокол

В `protocol/proto/platform/protocol/envelope.proto`, `AuthAccepted`: `bytes draft_key = 3;` — 32 байта. В `records.proto`:

```proto
// Несохранённые правки одной записи: в таком виде клиент держит их в файле черновика (D-092).
message Draft {
  // Снимок, относительно которого сделаны правки (D-094). Нет у записи, которую ещё не сохраняли.
  RecordSnapshot base = 1;
  ChangeSet changes = 2;
  // UUID, 16 байт. Есть, если правки ушли на сервер пакетом с таким id, а ответа ещё нет.
  bytes commit_id = 3;
}
```

### Шаг 2. Хранилище

- `SqlDialect::selectByKeys(table, columns, keys)` — `SELECT columns FROM table` с условием на каждый из `keys`; реализация в `PostgresDialect` через `where(keysEqual(keys, 1))`.
- `Accounts.hpp`: `kDraftKeyTable = "platform__draft_key"`, `findDraftKey(transaction, dialect, user)` → `std::optional<std::string>`, `addDraftKey(transaction, dialect, user, key)`.
- `Reorganization.cpp`: служебная таблица `platform__draft_key` — `user_id uuid` (первичный ключ), `key varchar(64)`, `created_at`; обе последние обязательные. Рядом с `kPasswordTable`.

### Шаг 3. Сервер

- `Login.hpp`: `std::string draftKey(ConnectionPool& pool, const kernel::Uuid& user);` — ключ пользователя, 32 байта. Есть в таблице — вернуть его. Нет — взять `lockKey("draft_key " + id)`, прочитать ещё раз и, если его всё ещё нет, создать: `RAND_bytes`, в базе — в шестнадцатеричном виде.
- `Session::login`: ключ запрашивается только после верного пароля, в потоках базы через `onInfobase`; `InfobaseLost` обрабатывается как у поиска пользователя. Ошибка базы пишется в журнал как «Не удалось выполнить вход: …».

### Шаг 4. Файлы пользователя

`client/include/platform/client/UserFiles.hpp`:

```cpp
#pragma once

#include <filesystem>
#include <optional>

// Всё, что в клиентской библиотеке зависит от ОС (D-099): место файлов пользователя и блокировка
// каталога. Реализация для Linux - в UserFilesLinux.cpp.
namespace platform::client {

// Каталог черновиков пользователя ОС (D-092). Его может ещё не быть. Пусто - домашний каталог
// неизвестен.
std::filesystem::path userDraftsFolder();

// Блокировка файла между программами и внутри одной. Снимается деструктором, а если программа
// завершилась или убита - самой ОС.
class FileLock {
public:
    // Создаёт файл, если его нет. Обе бросают std::runtime_error, если файл не открывается.
    // Ждёт, пока блокировку отпустят другие.
    static FileLock wait(const std::filesystem::path& file);
    // nullopt - её держит кто-то другой.
    static std::optional<FileLock> tryTake(const std::filesystem::path& file);

    FileLock(FileLock&& other) noexcept;
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    FileLock& operator=(FileLock&&) = delete;
    ~FileLock();

private:
    explicit FileLock(int descriptor) noexcept : descriptor_(descriptor) {}

    int descriptor_;
};

} // namespace platform::client
```

`client/src/UserFilesLinux.cpp` — единственный файл с вызовами Linux. Каталог — `$XDG_STATE_HOME/platform/drafts`, иначе `$HOME/.local/state/platform/drafts`; переменная с неполным путём не учитывается. Блокировка — `flock` на файле, открытом с `O_CLOEXEC` и правами `0600`; `EINTR` ожидание не прерывает.

### Шаг 5. Хранение черновиков

`client/src/Drafts.hpp`, наружу не выставляется:

```cpp
#pragma once

#include <platform/client/UserFiles.hpp>
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Черновики на диске (D-092): несохранённые правки переживают выход из программы и её сбой.
namespace platform::client {

// Несохранённые правки одной записи.
struct Draft {
    // Снимок, относительно которого сделаны правки. nullopt - запись ещё ни разу не сохраняли.
    std::optional<kernel::RecordSnapshot> base = {};
    kernel::ChangeSet changes = {};
    // Правки ушли на сервер пакетом с этим id, а ответа ещё нет.
    std::optional<kernel::Uuid> commit = {};
};

// Черновик, приведённый к нынешнему описанию.
struct RestoredDraft {
    kernel::Record record;
    std::shared_ptr<const kernel::RecordSnapshot> base = {};
    std::optional<kernel::Uuid> commit = {};
    // Правки, которые применить нельзя: "trade_product ID: weight = 5".
    std::vector<std::string> lost = {};
};

// Прежние имена Record, полей и табличных частей заменяет нынешними (D-051). Если часть правок
// пропала, commit пуст: такой пакет не должен уйти сам, без пользователя. KernelError, если
// черновик не подходит к описанию целиком.
RestoredDraft restoreDraft(const kernel::Schema& schema, Draft draft);

// Черновики одной запущенной программы в зашифрованных файлах, AES-256-GCM. Имена файлов и
// каталогов ничего не говорят о записях. Пока программа работает, её каталог заблокирован.
//
// Методы бросают std::runtime_error, если диск отказал. Не потокобезопасен.
class DraftStore {
public:
    struct Stored {
        // Под этим id черновик лежит на диске.
        kernel::Uuid file;
        // nullopt - файл повреждён.
        std::optional<Draft> draft = {};
    };

    // Каталог в root для черновиков пользователя с ключом key (32 байта) в базе place - адрес
    // сервера и имя. Забирает черновики программ, которые уже не работают.
    DraftStore(const std::filesystem::path& root, std::string key, const std::string& place);
    DraftStore(const DraftStore&) = delete;
    DraftStore& operator=(const DraftStore&) = delete;
    // Черновики остаются. Без них удаляет и каталог.
    ~DraftStore();

    // Всё, что есть, в том порядке, в котором черновики начаты.
    std::vector<Stored> load() const;
    // Прежний черновик заменяется целиком: после сбоя посреди записи на месте один из двух.
    void write(const kernel::Uuid& file, const Draft& draft) const;
    // Файла может и не быть.
    void remove(const kernel::Uuid& file) const;
    // Убирает негодный черновик, чтобы следующий запуск его не нашёл. Возвращает новое место файла.
    std::filesystem::path reject(const kernel::Uuid& file) const;

private:
    std::filesystem::path pathOf(const kernel::Uuid& file) const;
    // Переносит черновики из каталога программы, если она уже не работает.
    void adopt(const std::filesystem::path& folder) const;

    const std::string key_;
    // Общий для всех программ этого пользователя в этой базе.
    const std::filesystem::path scope_;
    const std::filesystem::path folder_;
    std::optional<FileLock> lock_;
};

} // namespace platform::client
```

`client/src/Drafts.cpp`:

- Файл — `PLDRAFT1`, 12 случайных байт, метка 16 байт, зашифрованное сообщение `Draft`. `PLDRAFT1` входит в проверяемые данные (AAD). Случайные байты новые при каждой записи.
- Каталоги: `root / SHA-256(ключ + place) / UUIDv7 программы / <uuid>.draft`. Хеш — в шестнадцатеричном виде. Файл `lock` есть и в общем каталоге, и в каталоге программы.
- Конструктор и деструктор работают под общей блокировкой. Конструктор создаёт свой каталог и забирает черновики из каталогов, блокировку которых удалось взять. Деструктор удаляет свой каталог, если черновиков в нём нет. Права на `root` — только владельцу.
- Запись — во временный файл `.new` и `rename`.
- `reject` переносит файл в `rejected` общего каталога.
- `restoreDraft`: описание Record ищется по имени, затем по прежним именам, то же с частями и полями. Значение без поля или неподходящего типа убирается; если оно из правок — попадает в `lost`, если из снимка — нет: его пользователь не вводил. Исходный снимок пересобирается через `Record::fromSnapshot(...).toSnapshot()`, чтобы порядок полей был как у сервера.

`client/src/DelayedTask.hpp` и `.cpp`:

```cpp
#pragma once

#include <platform/client/AsyncConnection.hpp>

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <stop_token>
#include <thread>

namespace platform::client {

// Ставит задачу в очередь Executor через delay после start. У самой очереди таймера нет: связи, а с
// ней и сетевого потока, в это время может не быть.
class DelayedTask {
public:
    DelayedTask(Executor executor, std::chrono::milliseconds delay, std::function<void()> task);
    DelayedTask(const DelayedTask&) = delete;
    DelayedTask& operator=(const DelayedTask&) = delete;

    // Срок уже идёт - ничего не меняет.
    void start();

private:
    void run(const std::stop_token& stop);

    const Executor executor_;
    const std::chrono::milliseconds delay_;
    const std::function<void()> task_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    bool started_ = false;
    // Последним: деструктор останавливает поток раньше, чем исчезнет остальное.
    std::jthread thread_;
};

} // namespace platform::client
```

Новые файлы добавить в `client/CMakeLists.txt`, библиотеке нужны `OpenSSL::Crypto` и `Threads::Threads` (`PRIVATE`).

### Шаг 6. `Workspace`

- `User` в `ConnectionTypes.hpp` получает `std::string draftKey`; `readUser` в `Requests.cpp` требует ровно 32 байта.
- Новый параметр конструктора после `schema` — `std::filesystem::path drafts`; пусто — черновиков нет. Новое событие в конце `WorkspaceEvents` — `std::function<void(const std::string& reason)> draftsFailed`: один раз, пока запись снова не удастся.
- Новый открытый тип и метод:

```cpp
// Что нашлось в черновиках при первом входе (D-092).
struct RecoveredDrafts {
    // Открыты вместе с несохранёнными правками.
    std::vector<RecordKey> edited = {};
    // Открыты и сохранены: прошлый запуск не дождался ответа на пакет, а сейчас ответ получен.
    std::vector<RecordKey> saved = {};
    // Что вернуть не удалось, тексты для пользователя.
    std::vector<std::string> problems = {};
};

// Заполнено, когда пришёл ответ на первый удачный login, и больше не меняется.
const RecoveredDrafts& recovered() const noexcept { return recovered_; }
```

- `Entry` хранит `commit` (id пакета без ответа), `draft` (id файла) и `draftChanged`.
- **Когда писать.** `create`, `edit`, ответ на `resolve` и `choose` ставят `draftChanged` и запускают `DelayedTask` на 1 секунду; он пишет все изменившиеся. `save` пишет черновик вместе с id пакета **до отправки**, ответ на пакет — ещё раз: сохранённая запись правок не имеет, и файл удаляется. `close` удаляет файл. Деструктор `Workspace` дописывает изменившиеся.
- **Что писать.** Правки `record.collectChanges()` и снимок `base`. Пока выбор при конфликте не закончен — `merge->mine` и `merge->base`. Правок нет — файла нет.
- **Первый вход**, в `restore` до подписки и повтора запросов: создать `DraftStore` с `place` = `host:port/база`, прочитать черновики, открыть записи. Черновик с `commit`: поставить пакет с тем же id в `requests_`, тогда `restore` повторит его раньше сверки; успех — в `recovered().saved`, отказ — в `edited`. Дальше запись сверяется с сервером, как все открытые.
- Повреждённый и неподходящий черновик — `reject` и текст в `problems`. Второй черновик уже открытой записи остаётся в файле до следующего запуска, текст в `problems`.
- Отказ диска не бросает исключений из методов `Workspace` и не мешает работать: только `draftsFailed`.

### Шаг 7. Консоль

- `ConsoleOptions::drafts` — последнее поле, по умолчанию пусто. `main.cpp` передаёт `userDraftsFolder()`; если он пуст, пишет предупреждение в `stderr`.
- После строки приветствия консоль печатает `problems`, затем «Сохранено в конце прошлого запуска: …» и «Осталось с прошлого запуска: …» по каждой записи, последняя становится текущей: «Текущая запись: … Все открытые - opened».
- `draftsFailed` — «Несохранённое не записывается на диск и при выходе пропадёт. ПРИЧИНА».
- В справке: несохранённое остаётся после выхода, ненужное убирают `close yes` и `reload yes`.

## Тесты

1. **`InfobaseTest.WorkspaceKeepsDrafts`**, новый, в `server/tests/WorkspaceTest.cpp`. Каталог временный (`server/tests/TestFolder.hpp`). Части:
   - черновики пишутся сами, в файлах нет ни значений, ни имени Record;
   - черновики работающей программы и другого пользователя не открываются;
   - ответ на пакет пропал (`TestProxy::dropReplies`), программа завершилась: новая находит запись сохранённой, версия выросла один раз;
   - запись изменили, пока программа не работала: она помечена, `Carry` переносит правки;
   - одну запись правили две программы: второй черновик открывается следующим запуском;
   - повреждённый файл: сообщение один раз.
2. **`Drafts.FollowSchemaChanges`**, новый, без базы, в `server/tests/DraftsTest.cpp`: переименования Record, поля и части ничего не теряют; пропавшее поле и другой тип попадают в `lost`, `commit` тогда пуст; Record убрали — `KernelError`.
3. **`InfobaseTest.ClientLogsIn`** — ключ одинаков у двух входов и разный у двух пользователей.
4. **`InfobaseTest.ConsoleClientsEditSameRecord`** — правка без `save`, `quit`, новый запуск, `save`.
5. **`ReleasedFormatStays`** в `InstalledModulesTest.cpp` — новая служебная таблица.

Тестов станет на 2 больше.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля классов — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- Вызовы Linux — только в `UserFilesLinux.cpp`. Публичные заголовки клиента не подключают OpenSSL и Boost.Asio.
- Ключ не пишется на диск клиента, в журнал сервера и в тексты ошибок.
- Списка форм на сервере и «Отложить» в задаче нет: это 4.6 и 4.7.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `kernel/`, `modules/`, `cmake/`, `.github/`. В `server/src/` — только `Login.*` и `network/Session.cpp`.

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

Сохранить в `reports/stage-4/05-drafts.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — что проверяет каждый, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
