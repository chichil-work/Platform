# Этап 4 · Подзадача 6 — Единая сессия

## Цель

Открытые записи у пользователя одни на всех устройствах: открыли или закрыли запись в одном клиенте — то же в остальных. Список хранит сервер, он переживает выход из клиента и перезапуск сервера.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- `client/include/platform/client/Workspace.hpp`, `client/src/Workspace.cpp` — рабочее место: открытые записи (`entries_`), правки, сохранение, конфликты, черновики. После входа и после обрыва `restore` отправляет подписку, повторяет запросы без ответа и сверяет открытые записи; `restoring_` считает, скольких ответов он ждёт, последний зовёт `finishRestoring`. События приходят отдельными задачами `Executor` через `announce`.
- `client/src/AsyncConnection.cpp` — соединение, которое не ждёт. Сообщение с номером запроса 0 прислал сам сервер. `client/src/ServerConnection.cpp` — то же с ожиданием, для тестов и команд. Запросы и разбор ответов обоих — в `client/src/Requests.cpp`.
- `client/src/Console.cpp` — консоль над `Workspace`.
- `server/src/network/Session.cpp` — одно соединение. Писатель `writeQueued` отправляет сначала ответ, потом уведомления. Запросы к базе идут через `onInfobase` в потоках базы (`runOnWorkers`), пример — `Session::commit`.
- `server/src/network/Notifications.cpp` — рассылка другим соединениям, `SessionContext::sessions` — все соединения.
- `storage/src/Reorganization.cpp` — список служебных таблиц `platform__…`: недостающую создаёт `update-infobase`. `storage/src/Accounts.cpp` — пример запросов к такой таблице.

## Зависимости

4.1–4.5 завершены, код закоммичен.

## Решения, под которые написана задача

- **D-090.** Сессия принадлежит пользователю в базе, а не соединению. По сети идут только имя Record и id, запись загружается, когда её показывают. Черновики у каждого устройства свои. Новая запись видна другим после первого сохранения. Запись со своими правками вслед за другим устройством не закрывается.
- **D-095.** Таблица `platform__open_form`: вид формы (карточка или список), Record, у карточки id. До 200 форм на пользователя. Остальным соединениям того же пользователя в той же базе сервер шлёт только «рабочее место изменилось», список они запрашивают сами. Формы, которых больше нет или которые нельзя читать, убираются.
- **D-093.** После обрыва рабочее место само приводит всё к состоянию сервера.
- **D-051.** Прежние имена Record перечислены в описании (`previousNames`).
- **D-098.** Одно правило — один тест, стороны правила — блоки `SCOPED_TRACE`.

## Что сделать

### Шаг 1. Ядро и хранилище

- `kernel::Schema::findRenamed(name)` → `std::shared_ptr<const RecordDescriptor>`: описание по нынешнему имени, затем по прежним, иначе `nullptr`. Такой же поиск Record в `client/src/Drafts.cpp` заменить этим методом.
- `storage/include/platform/storage/OpenForms.hpp` и `storage/src/OpenForms.cpp`:

```cpp
// Служебная таблица реорганизации, её создаёт reorganize.
inline constexpr const char* kOpenFormTable = "platform__open_form";

struct OpenForm {
    // UUIDv7, поэтому порядок id - порядок открытия.
    kernel::Uuid id;
    // Не длиннее 20 символов.
    std::string kind;
    // Имя Record, каким оно было, когда форму открыли.
    std::string record;
    // nullopt - форма не одной записи, а всего Record.
    std::optional<kernel::Uuid> recordId = {};
};

// Формы пользователя в порядке открытия.
std::vector<OpenForm> findOpenForms(Transaction& transaction, const SqlDialect& dialect,
                                    const kernel::Uuid& user);
void addOpenForm(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user,
                 const OpenForm& form);
void removeOpenForm(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& id);
```

- `Reorganization.cpp`: таблица `platform__open_form` — `id uuid` (первичный ключ), `user_id uuid`, `kind varchar(20)`, `record varchar(63)`, все обязательные, и необязательный `record_id uuid`.

### Шаг 2. Протокол

`protocol/proto/platform/protocol/envelope.proto`:

```proto
enum FormKind {
  FORM_KIND_UNSPECIFIED = 0;
  // Карточка записи.
  FORM_KIND_RECORD = 1;
  // Список записей Record.
  FORM_KIND_LIST = 2;
}

message Form {
  FormKind kind = 1;
  string record = 2;
  // 16 байт у карточки, у списка пусто.
  bytes id = 3;
}

message ChangeForms {
  repeated Form closed = 1;
  repeated Form opened = 2;
}

message OpenForms {
  repeated Form forms = 1;
}

message WorkspaceChanged {}
```

В `Envelope`: `ChangeForms change_forms = 19; OpenForms open_forms = 20; WorkspaceChanged workspace_changed = 21;`. Ответ на `ChangeForms` — всегда полный список, поэтому запрос без изменений его просто читает.

`Protocol.hpp`: `kMaxOpenForms = 200`, `kMaxFormChanges = 1000`, `enum class FormKind { Record, List }`, `struct Form { kind, record, std::optional<Uuid> id }` со сравнением, `struct FormChanges { closed, opened }`. `RecordMessages.hpp`: `toMessage(const Form&, v1::Form&)` и `fromMessage(const v1::Form&)`; неизвестный вид, список с id и карточка без id — `ProtocolError`.

### Шаг 3. Сервер

- `server/src/OpenForms.hpp` и `.cpp`:

```cpp
struct WorkspaceForms {
    // Все открытые формы пользователя в порядке открытия.
    std::vector<protocol::Form> forms = {};
    // Список стал другим.
    bool changed = false;
};

WorkspaceForms changeOpenForms(ConnectionPool& pool, const kernel::Schema& schema,
                               const kernel::Uuid& user, const protocol::FormChanges& changes);
```

  В одной транзакции: `lockKey("open_form " + id пользователя)`; права пользователя; прочитать формы. Убрать закрытые, повторы, неизвестные виды и Record, формы Record без права чтения и записи, которых нет (`RecordStorage::version` равна 0). Добавить открытые, если форма доступна, её ещё нет в списке и в нём меньше 200. Лишнее — не ошибка. `commit` — только если список изменился.
- `Replies`: `readChangeForms(request, schema)` — больше 1000 форм в поле, неизвестный Record и `ProtocolError` дают `InvalidRequest`; `setOpenForms(reply, forms)`.
- `Session::changeForms`: до входа — `BadRequest` «Сначала войдите». Работа в потоках базы, `InfobaseLost` — как у остальных запросов. Другая ошибка — `Internal`, в журнал «Не удалось обновить список открытых форм: …». Если `changed` — `publishWorkspaceChange(server_, *infobase_, *this)`.
- `Session::belongsTo(infobase, user)` и `notifyWorkspaceChanged()`: флаг `workspaceChanged_` вместо очереди, сколько раз список изменился — неважно. Писатель отправляет его после ответа и раньше `Notify`, `run` сбрасывает при закрытии.
- `publishWorkspaceChange` в `Notifications` — всем соединениям этого пользователя в этой базе, кроме автора.

### Шаг 4. Соединения клиента

- `Requests`: `changeFormsRequest(changes)`, `readOpenForms(reply)`. Без изменений в сообщении всё равно должно быть выбрано поле `change_forms`.
- `ServerConnection::changeForms(changes)` → `std::vector<protocol::Form>`; `WorkspaceChanged` он пропускает.
- `AsyncConnection::changeForms(changes, done)` и событие `ConnectionEvents::workspaceChanged` — последним в структуре.

### Шаг 5. `Workspace`

Открытое — новое:

```cpp
// Что тот же пользователь сделал с записью на другом устройстве (D-090).
enum class FormUpdate {
    // Открыл. Здесь она не загружена, пока не вызвать open.
    Opened,
    // Закрыл: здесь она тоже закрыта.
    Closed,
    // Закрыл, но здесь она остаётся открытой: у неё есть свои правки или она ждёт сервера.
    Kept
};

// WorkspaceEvents, сразу после updated.
std::function<void(const RecordKey&, FormUpdate)> formUpdated = {};

// Записи, которые пользователь открыл на других устройствах или в прошлый раз, а здесь они ещё не
// загружены: это делает open. Известны с ответа на login.
const std::vector<RecordKey>& elsewhere() const noexcept;
// Запись закрыли на другом устройстве, а здесь она осталась. open откроет её снова и там.
bool isClosedElsewhere(const RecordKey& key) const;
// Сервер сейчас узнаёт, что здесь открыли и закрыли. Если выйти раньше, может не узнать.
bool isSharing() const noexcept;
```

`opened()` отдаёт только загруженные записи. `close` принимает и ключ из `elsewhere()`.

Состояние формы — поле `form` в `Entry`, последнее, по умолчанию `Local`:

| Состояние | Значение |
|---|---|
| `Local` | Сервер о форме не знает: запись новая или ещё не сообщили |
| `Sent` | Сообщили, ответа нет |
| `Shared` | Открыта на всех устройствах |
| `Detached` | Закрыта на другом устройстве, здесь осталась |

Поля `Workspace`: `elsewhere_`; `closed_` — закрыто здесь, сервер ещё не подтвердил; `sharing_` — запрос в пути; `shareAgain_` — пока он в пути, что-то ещё изменилось.

- **`shareForms`.** Не `Restoring` и не `Online` — выйти, всё отправит `restore`. Запрос в пути — `shareAgain_ = true`. Иначе `sendForms`. Второй запрос одновременно не отправлять: ответ на первый вернул бы только что закрытое.
- **`sendForms(answered)`.** Закрытые — `closed_`; открытые — `Local` и `Sent` не новых записей, не больше 200, они становятся `Sent`. Ответ: связи нет — выйти; снять `sharing_`; при успехе убрать из `closed_` **отправленные** ключи и вызвать `takeForms`; отказ работе не мешает. Затем повтор, если стоит `shareAgain_`, и последним `answered()` — он может уничтожить `Workspace`.
- **`takeForms(forms)`.** Списки (`FormKind::List`) и ключи из `closed_` пропустить. Нет среди `entries_` — в `elsewhere_`; новые там — `Opened`, пропавшие — `Closed`. Открытые здесь: есть в списке — `Shared`; нет и был `Sent` — `Local`; нет и был `Shared` — закрыть и сообщить `Closed`, а если есть правки, запись `busy` или ещё не пришёл ответ на `login` — `Detached` и `Kept`. До ответа на `login` событий `Opened` и `Closed` нет: вызывающий прочитает `elsewhere()`.
- **`announceForm`.** Событие ждёт очереди, поэтому перед вызовом проверить, что оно ещё верно.
- **Когда вызывать `shareForms`.** `open` удался, а форма `Local` или `Detached`; `open` не удался — сервер уберёт запись, которой нет; `close` записи из `elsewhere`, `Sent` или `Shared`; первое сохранение записи с формой `Local`; событие `workspaceChanged`.
- **`open`.** Успех убирает ключ из `elsewhere_` и `closed_`. Пока шёл ответ, запись могли закрыть на другом устройстве: `heard_` для новой `Entry` создать снова.
- **`restore`.** `restoring_` начинается с 2: подписка и формы. `sendForms([this] { finishRestoring(); })` — после повтора запросов без ответа. Обрыв сбрасывает `sharing_` и `shareAgain_`.
- **Черновики.** У записи из черновика со снимком `base` форма сразу `Shared`: нет её в списке сервера — значит, её закрыли, пока программа не работала, и она станет `Detached`.

### Шаг 6. Консоль

- События: «Открыта на другом устройстве: RECORD ID», «Закрыта на другом устройстве: …», «Закрыта на другом устройстве, здесь остаётся открытой: …». Если после `Opened` или `Closed` пропала текущая запись, текущей нет никакой: «Текущей записи нет, выберите её: opened, затем use НОМЕР». Сама другую не выбирает: следующая команда изменила бы не ту запись.
- После входа, если `elsewhere()` не пуст: «Открыто в прошлый раз или на другом устройстве: N. Список - opened».
- `opened` — сначала загруженные, затем `elsewhere()` с продолжением нумерации: «N. RECORD ID, здесь не загружена: use N». `use` такой записи её открывает.
- В строке записи с `isClosedElsewhere` — «, закрыта на другом устройстве».
- После каждой команды дождаться `!isSharing()`: следующей может быть `quit`.
- Справка: открытые записи — одни на всех устройствах, несохранённое — у каждого своё.

## Тесты

1. **`InfobaseTest.DevicesShareWorkspace`**, новый, в `server/tests/WorkspaceTest.cpp`. Два рабочих места одного пользователя, одно через `TestProxy`. Части:
   - открыли на одном — `Opened` и `elsewhere()` на другом, несохранённой новой записи там нет, другому пользователю не пришло ни байта;
   - закрыли на одном — `Closed` на другом;
   - запись с правками остаётся: `Kept`, сохраняется, `open` снова открывает её везде;
   - закрыли без связи, сервер перезапустили: после подключения третье рабочее место видит только оставшуюся;
   - через `ServerConnection::changeForms`: отказ до входа, список открывается без повторов и закрывается, неизвестный Record — отказ, без права чтения список пуст, больше 200 форм не запоминается, форма удалённой записи пропадает.
2. **`InfobaseTest.ConsoleClientsEditSameRecord`** — `opened` и `use` записи с другого терминала, закрытая первым пропадает у второго.
3. **`ReleasedFormatStays`** в `InstalledModulesTest.cpp` — новая служебная таблица.

`Desk` в `WorkspaceTest.cpp` после `open`, `close` и `save` ждёт `!isSharing()`: иначе другое рабочее место узнает об открытом в непредсказуемый момент. Тестов станет на 1 больше.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля классов — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- Правки и значения полей в сообщения о формах не попадают. Пользователя сервер берёт из входа, в сообщениях его нет.
- Списки записей в `Workspace` и «Отложить» в задачу не входят: это 4.9 и 4.7. Формы-списки понимают протокол и сервер, клиент их не показывает и не закрывает.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `modules/`, `cmake/`, `.github/`. В `kernel/` — только `Schema.hpp` и `Schema.cpp`.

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

Сохранить в `reports/stage-4/06-shared-workspace.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — что проверяет каждый, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
