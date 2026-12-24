# Этап 3 · Подзадача 6 — Права

## Цель

Сервер проверяет права пользователя на каждом Fetch и Commit. Права выдаются ролями. Роли и роли пользователя — обычные Record, их меняют тем же Commit. Встроенная роль «Администратор информационной базы» даёт все права.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- 3.4 и 3.5: `server/src/Fetch.*` (`fetchRecords`), `server/src/CommitChanges.*` (`commitChanges`), `Session::fetch` и `Session::commit` в `NetworkServer.cpp`. Сейчас права не проверяются.
- Служебный модуль: `kernel/PlatformModule.*` (id встроенных пользователей, `records()`), `kernel/PlatformUser.*`. Его обновления — `server/src/PlatformUpdates.cpp` (версия 2: встроенные пользователи и логины).
- Правила `platform_user` — `RecordStorage::checkUser` в `storage/src/RecordStorage.cpp`, вызывается из `saveRecord` по изменениям после `applyChanges`.
- Таблица табличной части: `<record>__<part>`, колонки `id`, `record_id`, `line_number` (с 1), затем поля.
- Сейчас тестов 189.

## Зависимости

Подзадача 3.5 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-066.** Права через роли: `platform_role` с табличной частью прав (Record, чтение, изменение, пометка удаления), у `platform_user` — табличная часть ролей. «Администратор» даёт все права. Без права чтения ответ тот же, что для записи, которой нет.
- **D-071.** Сообщение `Error` закреплено; новый код в перечислении — можно.
- **D-081 (принято).** Администратор сервера — не роль в базе, он появится в `platform_catalog` на этапе 9. В этой подзадаче его не делать. Роль базы называется «Администратор информационной базы» и даёт права только на данные своей базы.
- **D-080 (принято):**
  - id роли «Администратор информационной базы» постоянный: `00000000-0000-8000-8000-000000000101`. Её строки прав не читаются. Её нельзя пометить на удаление, встроенного администратора нельзя её лишить (`ValidationFailed`).
  - Права — объединение ролей, не помеченных на удаление. Пользователь, помеченный на удаление, прав не имеет.
  - Права читаются из базы на каждом запросе, в его транзакции.
  - Изменять и помечать можно только то, что можно читать. Создание и изменение полей или строк — право изменения; любое изменение пометки удаления — право пометки.
  - `platform_user` и `platform_role` меняет только администратор.
  - Commit без права — `Error` с кодом `AccessDenied` (13), до ответа из журнала и до сохранения. Fetch без права чтения — `Missing`.

## Что сделать

1. `kernel`:
   - `PlatformRole.hpp/.cpp`: `platform_role`, обязательное `name` (строка 100), табличная часть `rights`: обязательное `record` (строка 63), `read`, `change`, `mark_deleted` (логические);
   - `PlatformUser`: табличная часть `roles`, обязательное поле `role` — ссылка на `platform_role`;
   - `PlatformModule`: `kInfobaseAdministratorRoleId`; `records()` возвращает пользователя и роль.
2. `storage`:
   - `AccessRights.hpp/.cpp`: `RecordRights{read, change, markDeleted}`, класс `AccessRights` с `isAdministrator`, `canRead`, `canChange`, `canMarkDeleted` по правилам D-080; `loadAccessRights(transaction, dialect, user)`;
   - `SqlDialect::selectUserRights()`: пользователь (не помечен) → его роли (не помечены) → строки прав через `LEFT JOIN`; колонки `role, record, read, change, mark_deleted`;
   - `RecordStorage`: `checkUser(changes, record)` — если изменены роли встроенного администратора, среди них должна остаться роль «Администратор информационной базы»; `checkRole(changes)` — роль «Администратор информационной базы» не помечается на удаление.
3. `server`:
   - `PlatformUpdates`: версия 3, обработчики `create_administrator_role` (роль от имени Системы) и `grant_administrator_role` (строка `00000000-0000-8000-8000-000000000201` в `platform_user__roles`; если строка добавлена, версия администратора +1, автор — Система);
   - `fetchRecords(pool, schema, user, items)`: без права чтения — `Missing`;
   - `commitChanges`: `CommitForbidden` после `begin()` и до блокировки по id;
   - `Session::commit`: `CommitForbidden` → `AccessDenied` с его текстом.
4. `protocol`: `ERROR_CODE_ACCESS_DENIED = 13`, `ErrorCode::AccessDenied = 13`.

## Тесты

- `InfobaseTest.ClientRespectsRights` (`server/tests/NetworkServerTest.cpp`), схема `firstVersion()`, входят `admin` и `user`:
  - у `user` без ролей: Fetch товара — `Missing`, Commit — `AccessDenied`;
  - администратор создаёт роль с чтением товаров и выдаёт её `user`: Fetch — снимок, Commit — `AccessDenied`;
  - в роль добавлено изменение товаров и право на `platform_role`: Commit товара проходит, пометка удаления — `AccessDenied`, изменение роли — `AccessDenied`;
  - администратор снимает с себя роль — ошибка с путём `roles`; помечает роль «Администратор информационной базы» — путь `deleted`.
- Поправить: `TableDefinition.EveryRecordAndTablePartHasTable` (новые таблицы), `PlatformModule.BuiltinUserIdsAreFixed` (id роли), `InstalledModules`-тест новой базы (версия администратора 2, роль и строка роли).

Тестов станет 190.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- Номера полей Protobuf не меняются. `Error` не трогать.
- SQL — только в `storage/src/postgres/` и в обработчиках обновлений (D-059).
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
