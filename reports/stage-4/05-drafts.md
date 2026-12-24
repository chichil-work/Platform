# Отчёт: этап 4, подзадача 5 «Черновики на диске»

Промпт: [prompts/stage-4/05-drafts.md](../../prompts/stage-4/05-drafts.md). Дата: 2026-12-24.

## 1. Файлы

Созданы:

- `client/include/platform/client/UserFiles.hpp`, `client/src/UserFilesLinux.cpp` — каталог черновиков и блокировка, всё, что зависит от ОС;
- `client/src/Drafts.hpp`, `client/src/Drafts.cpp` — шифрование, файлы, приведение к нынешнему описанию;
- `client/src/DelayedTask.hpp`, `client/src/DelayedTask.cpp` — задача в очередь через секунду;
- `server/tests/DraftsTest.cpp`, `server/tests/TestFolder.hpp`.

Изменены:

- `protocol/proto/platform/protocol/envelope.proto`, `records.proto` — ключ в ответе на вход, сообщение `Draft`;
- `storage/`: `SqlDialect.hpp`, `PostgresDialect.hpp`, `PostgresDialect.cpp`, `Accounts.hpp`, `Accounts.cpp`, `Reorganization.hpp`, `Reorganization.cpp` — таблица `platform__draft_key`;
- `server/src/Login.hpp`, `server/src/Login.cpp`, `server/src/network/Session.cpp` — создание и отправка ключа;
- `client/`: `CMakeLists.txt`, `ConnectionTypes.hpp`, `Requests.cpp`, `Workspace.hpp`, `Workspace.cpp`, `Console.hpp`, `Console.cpp`, `main.cpp`;
- `server/tests/`: `CMakeLists.txt`, `WorkspaceTest.cpp`, `ConsoleClientTest.cpp`, `NetworkServerTest.cpp`, `InstalledModulesTest.cpp`.

## 2. Команды и вывод

Ничего не собиралось и не запускалось, `clang-format` не проверялся: это делает владелец.

## 3. Тесты

Было 145, стало 147.

| Тест | Что проверяет |
|---|---|
| `InfobaseTest.WorkspaceKeepsDrafts` | Запись без участия пользователя, шифрование, чужие и занятые черновики, потерянный ответ на пакет, запись изменили за время простоя, два черновика одной записи, повреждённый файл |
| `Drafts.FollowSchemaChanges` | Переименования, пропавшее поле, другой тип, убранный Record |
| `InfobaseTest.ClientLogsIn` | Дополнен: ключ черновиков у каждого пользователя свой и не меняется |
| `InfobaseTest.ConsoleClientsEditSameRecord` | Дополнен: правка пережила `quit` |
| `ReleasedFormatStays` | Дополнен: таблица `platform__draft_key` |

## 4. Отклонения от задания

Нет.

## 5. Проблемы и вопросы

- Черновики привязаны к адресу, порту и имени базы в том виде, в каком их набрали: `localhost` и `127.0.0.1` — разные места. Иначе черновики открылись бы в копии базы, у которой тот же ключ.
- Файл не сбрасывается на диск принудительно (`fsync`): после `kill -9` он цел, а после отключения питания могут пропасть последние секунды правок.
- Ключ один на всё время: смена пароля черновиков не закрывает от того, кто уже получил ключ.
- Каталог `rejected` клиент сам не чистит.
