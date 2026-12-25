# Отчёт: этап 5, подзадача 4a «Сервер в фоне и ошибки сертификата»

Промпт: [prompts/stage-5/04a-stop-and-certificate.md](../../prompts/stage-5/04a-stop-and-certificate.md). Дата: 2026-12-25.

## 1. Файлы

Новые: `server/src/ServerProcess.hpp`, `server/src/ServerProcess.cpp` — номер процесса сервера в имени подключения и остановка процесса; `server/src/BackgroundRun.hpp`, `BackgroundRun.cpp` — уход в фон и журнал.

Изменённые:

- `storage/include/platform/storage/DatabaseServer.hpp`, `storage/src/postgres/PostgresServer.*`, `PostgresConnection.*` — имя подключения и `tablesLockHolder`;
- `server/src/InfobaseManager.*` — `runningServer`, `isHeld`; `server/src/CommandLine.*` — `status`, `stop`, номер процесса в выводе `run`; `server/src/main.cpp`, `Settings.*` — `run` в фоне и ключ `log`; `server/CMakeLists.txt`;
- `client/src/Connect.*`, `AsyncConnection.cpp`, `ServerConnection.cpp`, `client/CMakeLists.txt` — причина отказа по сертификату;
- `server/tests/CommandLineTest.cpp`, `AsyncConnectionTest.cpp`, `SettingsTest.cpp`, `TestCertificate.hpp` — новый тест один, `ServerRunsInBackgroundUntilStopped`;
- `README.md`, `.vscode/tasks.json` — новые команды; `.vscode/launch.json` — отладка с `--foreground`.

## 2. Команды и вывод

| Где | Сборки | Предупреждений | Тесты |
|---|---|---|---|
| Стенд, Ubuntu 26.04, GCC 13 и 15 | `release`, `asan` | 0 | 146 из 146 в каждой |
| Стенд, GCC 15 | `tsan` | 0 | 38 из 38, только сеть, базы и потоки |
| Windows 11, MSVC 19.52 | `windows-debug`, `windows-release` | 0 | 69 из 69 в каждой |
| Windows 11, Clang 22.1.3 | `windows-clang` | 0 | 69 из 69 |

Под Windows прогон был до ухода в фон: после него менялся только сервер.

Проверено на стенде скриптом, настоящими программами:

- `run` в настоящем терминале возвращает приглашение, следующие команды работают; терминал закрыт — `status` показывает тот же процесс, клиент подключается, второй `run` называет номер процесса, `stop` останавливает, код 0;
- `run | cat` завершается, `stop` сразу после `run` останавливает сервер чисто;
- порт занят, PostgreSQL выключен, журнал не открыть — ошибка в терминале, код 1;
- `run --foreground` останавливается по Ctrl+C;
- в журнале у каждой строки есть время, файл читают только владелец и группа;
- приостановленный сервер (SIGSTOP) после `stop` завершается сам: «Сервер остановлен», код 0;
- `stop --force` завершает сразу, новый `run` тут же запускается;
- сервера нет или PostgreSQL выключен — ошибка и код 1;
- клиент различает: адреса нет в сертификате, прежний `server.crt` с тем же именем, вышедший срок. Первые два проверены и клиентом под Windows.

Не проверено при сдаче: Ubuntu 24.04, CI, сервер другого пользователя (на стенде нет `sudo`), сервер на другой машине.

Проверка владельца, 2026-12-26: всё зелёное.

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- Решение D-113 принято владельцем 2026-12-26.
- Сервер прежней сборки команда `stop` не остановит: номера процесса в имени его подключения нет. Она напечатает, как найти процесс через `pgrep`.
