# Этап 4 · Подзадача 7 — «Отложить»

## Цель

Недоделанную запись можно отложить на одном устройстве, продолжить и сохранить на другом. Правки лежат на сервере отдельно от самих записей, видит их только автор. После сохранения отложенное исчезает.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- `client/src/Workspace.cpp` — рабочее место. `Entry` — открытая запись: `record`, исходный снимок `base`, незаконченный выбор `merge`, `outdated`, `busy`, файл черновика `draft`, состояние формы `form`. `request` отправляет запрос и повторяет его после обрыва, пока не придёт ответ. `shareForms` сообщает серверу об открытом и закрытом, ответ разбирает `takeForms`.
- `client/src/Drafts.cpp` — черновики на диске: сообщение `v1::Draft` в зашифрованном файле. `restoreDraft` приводит правки к нынешнему описанию Record.
- `client/src/Requests.cpp` — запросы и разбор ответов для `AsyncConnection` и `ServerConnection`. `client/src/Console.cpp` — консоль над `Workspace`.
- `server/src/OpenForms.cpp` — открытые формы пользователя, образец для этой задачи. `server/src/CommitChanges.cpp` — сохранение пакета в одной транзакции. `server/src/network/Session.cpp` — одно соединение, `Replies.cpp` — разбор запросов и ответы, `publishWorkspaceChange` сообщает остальным соединениям пользователя.
- `storage/src/OpenForms.cpp` — запросы к служебной таблице. Список служебных таблиц — `reorganizationTables` в `storage/src/Reorganization.cpp`, недостающую создаёт `update-infobase`.

## Зависимости

4.1–4.6 завершены, код закоммичен.

## Решения, под которые написана задача

- **D-091.** Правки уходят на сервер один раз, по команде. Лежат в служебной таблице, а не как Record: на данные и других пользователей не влияют, обязательные поля могут быть пустыми. Автора сервер берёт из входа, в сообщениях его нет. На чужое отложенное ответ — «не найдено», в том числе администратору базы. Права и правила модулей проверяет обычное сохранение, после него отложенное удаляется.
- **D-095.** Таблица `platform__postponed`, до 200 отложенных на пользователя. Одну запись отложили с двух устройств: сервер ничего не заменяет молча, второе получает отказ и выбор. Отложенное отдаётся, только если автор вправе читать Record. Другим соединениям пользователя — только `WorkspaceChanged`.
- **D-094.** Запись изменили, пока правки были отложены: предупреждение при открытии и те же три действия. Для них нужен исходный снимок, поэтому он откладывается вместе с правками.
- **D-046, D-093.** Запрос без ответа повторяется, результат от этого не меняется: номер отложенного создаёт клиент.
- **D-051.** Прежние имена Record перечислены в описании, поиск — `Schema::findRenamed`.
- **D-098.** Одно правило — один тест, стороны правила — блоки `SCOPED_TRACE`.

## Что сделать

### Шаг 1. Хранилище

`storage/include/platform/storage/Postponed.hpp` и `storage/src/Postponed.cpp`:

```cpp
inline constexpr const char* kPostponedTable = "platform__postponed";

struct PostponedRow {
    kernel::Uuid id;
    std::string record;
    kernel::Uuid recordId;
    kernel::DateTime time;
};

// Без содержимого, от давнего к новому: по time, затем по id.
std::vector<PostponedRow> findPostponed(Transaction&, const SqlDialect&, const kernel::Uuid& user);
std::optional<std::string> findPostponedContent(Transaction&, const SqlDialect&,
                                                const kernel::Uuid& user, const kernel::Uuid& id);
void addPostponed(Transaction&, const SqlDialect&, const kernel::Uuid& user,
                  const PostponedRow& row, const std::string& content);
void removePostponed(Transaction&, const SqlDialect&, const kernel::Uuid& user,
                     const kernel::Uuid& id);
```

Каждый запрос ограничен `user_id`. Таблица: `id uuid` (первичный ключ), `user_id uuid`, `record varchar(63)`, `record_id uuid`, `postponed_at` (момент), `content text`; все колонки обязательные.

### Шаг 2. Протокол

`records.proto`: в `Draft` добавить `bytes postponed_id = 4`. `envelope.proto`:

```proto
// ErrorCode: ERROR_CODE_LIMIT_REACHED = 14
// Commit:      repeated bytes postponed = 3
// ChangeForms: repeated bytes dropped = 3
// OpenForms:   repeated Postponed postponed = 2

message Postponed {
  bytes id = 1;
  string record = 2;
  bytes record_id = 3;
  // Микросекунд от 1970-01-01T00:00:00Z.
  sint64 postponed_at = 4;
}
message Postpone {
  bytes id = 1;
  Draft draft = 2;
  // Прежнее отложенное этой записи, вместо которого это. Пусто - его не было.
  bytes replaces = 3;
}
message PostponeResult {
  oneof result {
    Postponed accepted = 1;
    Postponed existing = 2;
  }
}
message FetchPostponed { bytes id = 1; }
// Нет draft - нет и такого отложенного.
message PostponedDraft { Draft draft = 1; }
```

В `Envelope`: `postpone = 22`, `postpone_result = 23`, `fetch_postponed = 24`, `postponed_draft = 25`.

`Protocol.hpp`: `kMaxPostponed = 200`, `ErrorCode::LimitReached = 14`, поле `FormChanges::dropped` и структуры:

```cpp
struct Draft {
    std::optional<kernel::RecordSnapshot> base = {};
    kernel::ChangeSet changes = {};
    // Только у черновика на диске: пакет, который уже отправлен.
    std::optional<kernel::Uuid> commit = {};
    // Только у черновика на диске: отложенное, которое эти правки продолжают.
    std::optional<kernel::Uuid> postponed = {};
};
struct Postponed { kernel::Uuid id; std::string record; kernel::Uuid recordId; kernel::DateTime time; };
struct PostponeResult { bool accepted = false; Postponed postponed; };
struct WorkspaceState { std::vector<Form> forms = {}; std::vector<Postponed> postponed = {}; };
```

`Postponed` сравнивается целиком. `Draft` переезжает сюда из `client/src/Drafts.hpp`, там остаётся `using protocol::Draft;`. Перевод `Draft` и `Postponed` в сообщения и обратно — `toMessage` и `fromMessage` в `RecordMessages.hpp` и `RecordCodec.cpp`; `Drafts.cpp` пользуется ими же.

### Шаг 3. Сервер

- `server/src/Base64.hpp` и `.cpp`: `toBase64` и `fromBase64` переносятся из `Password.cpp` без изменений.
- `server/src/Postponed.hpp` и `.cpp`. Содержимое — `v1::Draft` в base64:

```cpp
// Отложить нельзя. Текст - для пользователя.
class PostponeRefused : public std::runtime_error; // с protocol::ErrorCode code()

protocol::PostponeResult postpone(ConnectionPool&, const kernel::Schema&, const kernel::Uuid& user,
                                  const kernel::Uuid& id, const protocol::Draft& draft,
                                  const std::optional<kernel::Uuid>& replaces);
std::optional<protocol::Draft> readPostponed(ConnectionPool&, const kernel::Schema&,
                                             const kernel::Uuid& user, const kernel::Uuid& id);
std::vector<protocol::Postponed> listPostponed(storage::Transaction&, const storage::SqlDialect&,
                                               const kernel::Schema&, const storage::AccessRights&,
                                               const kernel::Uuid& user);
```

  `postpone` в одной транзакции: `lockKey("postponed " + id пользователя)`; нет права читать Record — `AccessDenied`. Затем отложенное той же записи:

  | Что есть | Что сделать |
  |---|---|
  | То же `id` | Повтор: ответить `accepted`, ничего не менять |
  | Другое, его номер — `replaces` | Удалить его, добавить новое |
  | Другое | Ничего не менять, ответить `existing` |
  | Нет, но строк у пользователя уже 200 | `LimitReached`; считаются и те, что сейчас не прочитать |
  | Нет | Добавить |

  `listPostponed` отдаёт только известные Record (`findRenamed`, имя — нынешнее) с правом чтения. Остальное не удалять: право могут вернуть. `readPostponed` отдаёт только то, что есть в этом списке.
- `changeOpenForms`: удаляет `changes.dropped` из видимого пользователю, отдаёт `ChangedWorkspace{WorkspaceState state, bool changed}`.
- `commitChanges(…, postponed)`: после `storage.save` и до `commit()` удалить эти отложенные пользователя.
- `Replies`: `readPostponedOf(Commit)`, `readPostpone`, `readFetchPostponed`, `setWorkspace`, `setPostponeResult`, `setPostponedDraft`. `InvalidRequest`: неверный id, неизвестный Record, снимок не той записи или не той версии, от которой сделаны правки.
- `Session`: обработчики `postpone` и `fetchPostponed`. Общий для них и `changeForms` конец — потоки базы, `PostponeRefused`, `InfobaseLost`, журнал и `Internal` — вынести в `perform(action, failed, reply)`. После принятого `Postpone`, изменившего что-то `ChangeForms` и сохранения с отложенным вызвать `publishWorkspaceChange`.

### Шаг 4. Соединения клиента

В обоих классах: `postpone(id, draft, replaces)`, `fetchPostponed(id)`, у `commit` — ещё и список отложенного, по умолчанию пустой, `changeForms` отдаёт `WorkspaceState`. В `AsyncConnection` ответ приходит в `Callback`.

### Шаг 5. `Workspace`

```cpp
// Эту запись уже отложили на другом устройстве. Правки на месте, ничего не изменилось.
class PostponeConflict : public WorkspaceError; // с const protocol::Postponed& existing()

struct ResumedRecord {
    RecordKey key;
    // Правки, которые больше не подходят к описанию Record.
    std::vector<std::string> lost = {};
};

// WorkspaceEvents, сразу после formUpdated.
std::function<void()> postponedChanged = {};

const std::vector<protocol::Postponed>& postponed() const noexcept;
void postpone(const RecordKey& key, const std::optional<kernel::Uuid>& replaces,
              Callback<void> done);
void resume(const kernel::Uuid& id, Callback<ResumedRecord> done);
void dropPostponed(const kernel::Uuid& id);
```

Новое поле `Entry::postponed`, последнее, — отложенное, которое продолжает эта запись. Поля `Workspace`: `postponed_` и `dropped_` — удалено здесь, сервер ещё не подтвердил.

- **`Entry::edits()`.** Все правки и снимок, от которого они сделаны. Пока выбор не закончен, это `merge->mine` и `merge->base`. Им же пользуется `writeDraft`.
- **`postpone`.** Правок нет — `WorkspaceError`. Номер создаётся один раз, до `request`: при повторе он тот же. `replaces` не задан — подставить `Entry::postponed`. Пока ответа нет, запись `busy`. Принято — внести в `postponed_` и закрыть запись, как `close`; закрывать только после ответа. `existing` — тоже внести в `postponed_`, запись оставить, бросить `PostponeConflict`.
- **`resume`.** Запись открыта и в ней есть правки или она `busy` — `WorkspaceError`; проверить и до запроса, и после ответа. Одним `request`: `fetchPostponed`, затем `load` записи, если у правок есть снимок. Прочитать запись не удалось — открыть правки всё равно: причину покажет `save`. Нет связи — повторится весь запрос. Дальше `restoreDraft`, новая или прежняя `Entry`, `takeFresh` со свежей записью (он и поставит `outdated`), черновик, форма — как в `open`. Отложенного нет — убрать из `postponed_` и `WorkspaceError`.
- **`dropPostponed`.** Убрать из `postponed_`, внести в `dropped_`, `shareForms`. Работает и без связи.
- **`save`.** В пакете — `Entry::postponed`. Успех убирает его из `postponed_` и из записи.
- **`Reload`** сбрасывает `Entry::postponed`: правки отброшены, а отложенное остаётся в списке.
- **Черновик** хранит `postponed`, `recoverDraft` его возвращает.
- **Ответ на `changeForms`.** Пропустить то, что есть в `dropped_`. Список стал другим — событие `postponedChanged`, но не до ответа на `login`.

### Шаг 6. Консоль

- `postpone [replace]` — отложить текущую запись; текущей становится другая, как после `close`. Конфликт: «Не отложено: у этой записи уже есть отложенные правки, ВРЕМЯ» и два выхода — `postpone replace` и `close yes`.
- `postponed` — нумерованный список: Record, id, время.
- `resume НОМЕР` — открыть, показать пропавшие правки и запись; если `isOutdated` — сказать об этом и назвать `carry`, `compare`, `reload`.
- `drop НОМЕР yes` — удалить, без `yes` только предупредить.
- Номера относятся к последнему показанному списку: консоль помнит id. Списка ещё не показывали — «Сначала postponed: …».
- После входа — «Отложено: N. Список - postponed». По событию `postponedChanged` — «Отложенное изменилось на другом устройстве. Список - postponed». После `open` записи без правок, у которой есть отложенное, — подсказка про `resume`.

## Тесты

1. **`InfobaseTest.PostponedRecordContinuesElsewhere`**, новый, в `server/tests/WorkspaceTest.cpp`:
   - отложили на одном рабочем месте, продолжили и сохранили на другом: до сохранения версия прежняя, после — отложенного нет нигде и в таблице пусто;
   - одну запись отложили двое: `PostponeConflict`, правки на месте, замена по номеру; запись тем временем изменили — `isOutdated`, перенос, сохранение;
   - новая запись, программа перезапущена после `resume`, сохранение убирает отложенное;
   - ответ не дошёл (`TestProxy::dropReplies`): строка одна, номер тот же; затем удаление;
   - строку в таблице отдали другому пользователю: администратор её не читает, не удаляет ни через `changeForms`, ни через `commit`; без права чтения её не видит и автор, но она не пропадает;
   - 201-я запись — `LimitReached`, правки на месте.
2. **`InfobaseTest.ConsoleClientsEditSameRecord`** — `postpone`, `postponed`, `resume`, `drop` без `yes`. Уведомление с другого терминала может напечататься и до, и после ответа на команду, поэтому `createIn` берёт id из строки «Новая запись RECORD ID», а не последнее слово вывода.
3. **`ReleasedFormatStays`** — новая таблица. **`DevicesShareWorkspace`** — ответ `changeForms` теперь структура.

Тестов станет на 1 больше.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля классов — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- Для пользователя это «отложенное», а не «черновик»: слово «черновик» занято.
- Права на изменение и правила модулей при откладывании не проверять.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `kernel/`, `modules/`, `cmake/`, `.github/`.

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

Сохранить в `reports/stage-4/07-postpone.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — что проверяет каждый, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
