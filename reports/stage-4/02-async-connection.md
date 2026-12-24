# Отчёт: этап 4, подзадача 2 «Сетевой поток клиента»

Промпт: [prompts/stage-4/02-async-connection.md](../../prompts/stage-4/02-async-connection.md). Дата: 2026-12-24.

## 1. Файлы

Созданы:

- `client/include/platform/client/AsyncConnection.hpp`, `client/src/AsyncConnection.cpp` — соединение со своим потоком;
- `client/include/platform/client/TaskQueue.hpp`, `client/src/TaskQueue.cpp` — очередь задач для консоли и тестов;
- `client/include/platform/client/ConnectionTypes.hpp`, `client/src/ConnectionTypes.cpp`, `client/src/Connect.hpp`,
  `client/src/Connect.cpp`, `client/src/Requests.hpp`, `client/src/Requests.cpp` — общее с `ServerConnection`;
- `server/tests/AsyncConnectionTest.cpp`.

Изменены:

- `client/include/platform/client/ServerConnection.hpp`, `client/src/ServerConnection.cpp` — работают через общие файлы;
- `protocol/include/platform/protocol/MessageChannel.hpp`, `protocol/src/MessageChannel.cpp` — счётчики байтов;
- `client/CMakeLists.txt`, `server/tests/CMakeLists.txt`, `.github/workflows/ci.yml`.

## 2. Команды и вывод

Ничего не собиралось и не запускалось, `clang-format` не проверялся: это делает владелец.

## 3. Тесты

Было 140, стало 143. PostgreSQL нужен только первому.

| Тест | Что проверяет |
|---|---|
| `InfobaseTest.AsyncClientWorks` | Запросы подряд, порядок ответов, `Ping`, уведомления, конфликт, счётчики |
| `AsyncConnection.ReportsLostServer` | Обрыв замечен в срок, порядок отказов, невозможное подключение |
| `AsyncConnection.DestroyedConnectionIsSilent` | После уничтожения ничего не приходит |

## 4. Отклонения от задания

Нет.

## 5. Проблемы и вопросы

- Поиск имени сервера прервать нельзя. Если его в этот момент уничтожить, поток вызывающего подождёт систему.
