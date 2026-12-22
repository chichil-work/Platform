# Этап 3 · Подзадача 5 — Commit по сети

## Цель

Вошедший пользователь сохраняет пакет изменений: либо все записи, либо ни одной. Ответ содержит новые версии записей. Конфликт и ошибки проверки называют запись. Пакет, повторённый после обрыва связи, второй раз не применяется.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- 3.4: `Fetch` в `envelope.proto`, `RecordMessages.hpp` (`toMessage` и `fromMessage` для снимка), `server/src/Fetch.*`, `Session::fetch` в `NetworkServer.cpp`, `ServerConnection::fetch`.
- `storage::RecordStorage::save(commit, user)`: сохраняет пакет и пишет журнал `platform_change`, у которого колонка `commit_id` с индексом. Запись, которая не изменилась, в журнал не попадает. Внешние ключи отложены до фиксации: `DEFERRABLE INITIALLY DEFERRED`.
- `kernel::VersionConflict` знает только версии, `storage::ValidationFailed` — только Record.
- Сейчас тестов 188.

## Зависимости

Подзадача 3.4 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-046.** Пакет сохраняется целиком. id пакета создаёт клиент, сервер пишет этот id в журнал.
- **D-067.** Ответ на Commit — новые версии и служебные поля, конфликт, ошибки проверки или отказ. Повтор того же пакета от того же пользователя получает прежний ответ из журнала. Текст PostgreSQL клиенту не уходит.
- **D-071.** Сообщение `Error` закреплено, новых полей в нём нет.
- **D-079 (принято):**
  - В пакете до 1000 записей. Commit — только после входа.
  - На весь пакет отвечают `BadRequest`, если id пустой, Record неизвестен, запись повторяется или изменения неверны.
  - Если пакет сохранён: по каждой записи — версия, а у действительно изменённой — ещё кто и когда сохранил.
  - Конфликт и ошибки проверки приходят ответом `CommitRejected`. Ссылка на запись, которой нет, — код `MissingReference`.
  - Повторы пакета упорядочивает блокировка по id. Ответ на повтор собирается из журнала. Если пакет в журнале от другого пользователя или в нём нет создаваемой записи — `BadRequest`.

## Что сделать

1. `storage`:
   - `MissingReference : StorageError`: SQLSTATE 23503 в `PostgresTransaction::commit` и `checkReferences`;
   - `Transaction::lockKey(key)`: `pg_advisory_xact_lock(7305, hashtext($1))`;
   - `ValidationFailed(record, id, errors)` с методами `record()` и `id()`;
   - `RecordConflict : kernel::VersionConflict` с `record()` и `id()`, бросается в `saveRecord`;
   - `RecordStorage::committed(commitId)` возвращает `CommittedRecord{record, id, SaveStamp}`; `SqlDialect::selectCommit()`.
2. `protocol`:
   - в `envelope.proto`: `Commit`, `SavedRecord`, `Committed`, `VersionConflict`, `FieldError`, `ValidationFailure`, `CommitRejected`; поля 13–15 `Envelope`; коды 10–12;
   - в `Protocol.hpp`: `kMaxCommitChanges`, `ErrorCode::Conflict`, `ValidationFailed`, `MissingReference`, `SavedRecord{version, optional<SaveStamp>}`;
   - в `RecordMessages.hpp`: `toMessage` и `fromMessage` для `ChangeSet`.
3. `server`:
   - `CommitChanges.*` — `commitChanges(pool, schema, user, commit)`:
     1. блокировка `lockKey("commit " + id)`;
     2. поиск пакета в журнале (если найден, `CommitMismatch` по правилам D-079);
     3. `save` и `commit()`.
   - `NetworkServer` — `Session::commit`:
     - проверки до базы;
     - работа в `workers`;
     - перевод исключений: `RecordConflict` и `ValidationFailed` → `CommitRejected`; `MissingReference` → `MissingReference`; `CommitMismatch` и `KernelError` → `BadRequest`; остальные → запись в журнал «Не удалось сохранить пакет: …» и `Internal`. Сначала ловится `RecordConflict`, потом `KernelError`.
4. `client`: `ServerConnection::commit(commit)`; исключения `CommitConflict` и `CommitInvalid` (наследники `ServerError`).

## Тесты

- `InfobaseTest.ClientCommits` (`server/tests/NetworkServerTest.cpp`), схема — товар с обязательным `title` и ссылкой `owner` на пользователя:
  - Commit до входа;
  - создание: версия 1, автор — администратор;
  - повтор того же пакета: то же время, запись не создаётся второй раз;
  - изменение и его повтор: версия 2, Fetch показывает 2;
  - конфликт: id и версии 1 и 2;
  - пустой `title`: ошибка с путём `title`;
  - ссылка на несуществующего пользователя: `MissingReference`;
  - соединение после отказов живо.
- Одновременный повтор не тестируется: его исключает блокировка.

Тестов станет 189.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- Номера полей Protobuf не меняются. `Error` не трогать.
- SQL — только в `storage/src/postgres/` (D-059).
- `client/include` и `server/src/*.hpp` — без Boost, OpenSSL и Protobuf.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- `grep -rn 'boost\|openssl\|pb\.h' client/include server/src/*.hpp` ничего не находит.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
