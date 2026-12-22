# Этап 3 · Подзадача 3 — Вход

## Цель

Пользователь входит в информационную базу по логину и паролю: пароль задаёт администратор командой `platform_server set-password`, клиент присылает `Auth` после Handshake. Неверный пароль удлиняет ожидание следующей попытки.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- 3.2: `protocol/proto/platform/protocol/envelope.proto`, `MessageChannel`, `server/src/NetworkServer.*` (сессия, Handshake, рабочие потоки `workers`), `InfobaseRegistry`, `client/…/ServerConnection.hpp`.
- `kernel/…/PlatformUser.hpp` (поле `name`), `PlatformModule.hpp` (встроенные пользователи), `server/src/PlatformUpdates.cpp` (обработчик версии 1 создаёт их).
- `storage/src/Reorganization.cpp`: `reorganizationTables()`, `ensureServiceTables()`; `RecordStorage::saveRecord`.
- Сейчас тестов 182.

## Зависимости

Подзадача 3.2 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-026.** Встроенных пользователей нельзя удалить, пароли — не в Record.
- **D-065.** Логин и пароль платформы, scrypt OpenSSL с солью в `platform__password`, первый пароль — `set-password` на машине сервера, неверный пароль удлиняет задержку, сессия живёт с соединением, «Система» по сети не входит.
- **D-059.** SQL — только в `storage/src/postgres/`.
- **D-061.** Всё, что относится к одной базе, — в её `OpenInfobase`.
- **D-072.** `run` таблиц не меняет.
- **D-077.** Поле `login` у `platform_user`; встроенные логины `admin`, `user`, `system`; `platform__password` — служебная таблица реорганизации, её нехватка в реорганизованной базе — действие; формат хеша `scrypt$15$8$1$соль$хеш`; задержка 1 с, вдвое, до 32 с, очередь попыток; один ответ на все отказы; 10 секунд — на Handshake и Auth вместе; кадры до 64 КиБ — до входа.

## Что сделать

1. `kernel`: `PlatformUser::kLogin` (`string(64)`, необязательное), у `BuiltinUser` поле `login`.
2. `server/src/PlatformUpdates.cpp`: версия 2, обработчик `set_builtin_logins` — логины встроенным, если не заданы.
3. `storage`:
   - `Accounts.hpp`: `kPasswordTable`, `Account`, `findAccounts`, `findUsersByLogin` (без таблицы паролей: проверка логина при сохранении), `setPasswordHash`;
   - `SqlDialect::selectAccounts()`, `selectUsersByLogin()` и реализация в `PostgresDialect`;
   - `platform__password` (`user_id` uuid, первичный ключ, без внешнего ключа; `hash` string(200); `updated_at`) в `reorganizationTables()`;
   - `ensureServiceTables()`: если `platform__module` уже есть, недостающая таблица или колонка — действие отчёта;
   - `RecordStorage::checkUser`: встроенного пользователя нельзя пометить на удаление, занятый логин — `ValidationFailed`.
4. `server`:
   - `Password.*`: `hashPassword`, `verifyPassword` (без хеша — та же работа с пустышкой, `CRYPTO_memcmp`, только свои параметры);
   - `LoginAttempts.*`: `reserve`, `failed`, `succeeded` с явным временем; член `OpenInfobase`;
   - `Login.*`: `findLoginCandidate` (ключ попыток — id учётной записи), `checkLogin`;
   - `InfobaseManager::setPassword`; команда `set-password ИМЯ ЛОГИН`, пароль — через `RunEnvironment::readPassword`, в `main` — из терминала без эха, дважды;
   - `NetworkServer`: `Auth` после Handshake; поиск и проверка пароля — в `workers`, ожидание задержки — `steady_timer` сессии, `stop()` его отменяет; `NetworkTimeouts::loginDelay`; срок до входа — один, от подключения; предел кадра до входа — `kMaxGreetingBytes`. OpenSSL — только в `.cpp`, `OpenSSL::Crypto` — PRIVATE.
5. `protocol`: `Auth`, `AuthAccepted` (поля 9 и 10 `Envelope`), `ERROR_CODE_AUTH_FAILED = 8` и `ErrorCode::AuthFailed`.
6. `client`: `ServerConnection::login(login, password)` → `User{id, name}`.

## Тесты

- `Password.HashesWithSaltAndVerifies`, `LoginAttempts.DelayGrowsAndResets` (`server/tests/PasswordTest.cpp`, без PostgreSQL).
- `RecordStorageTest.ProtectsUsers`: встроенного не пометить, `ADMIN` занят после `admin`, свой логин не мешает.
- `InfobaseTest.SetPasswordCommand`: успех, замена, «Система», нет логина, пустой пароль; в `RejectsWrongCommands` — `set-password a` и `set-password a b c`.
- `InfobaseTest.ClientLogsIn`: Auth до Handshake, «Система», нет логина, неверный пароль, задержка второй попытки не меньше `loginDelay`, вход без учёта регистра, повторный вход.
- Дополнить: `PlatformModuleTest`, `InstalledModulesTest` (логины, выпущенный формат `platform__password`).

Тестов станет 187.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- Пароль не передаётся в аргументах команды и не пишется в вывод.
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
- `grep -rn 'boost\|openssl' client/include server/src/*.hpp` ничего не находит.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
