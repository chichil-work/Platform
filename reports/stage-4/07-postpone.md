# Отчёт: этап 4, подзадача 7 «Отложить»

Промпт: [prompts/stage-4/07-postpone.md](../../prompts/stage-4/07-postpone.md). Дата: 2026-12-24.

## 1. Файлы

Созданы:

- `storage/include/platform/storage/Postponed.hpp`, `storage/src/Postponed.cpp` — строки таблицы `platform__postponed`;
- `server/src/Postponed.hpp`, `server/src/Postponed.cpp` — кому что отдать, замена, предел;
- `server/src/Base64.hpp`, `server/src/Base64.cpp` — перенесено из `Password.cpp`, теперь нужно в двух местах.

Изменены:

- `protocol/`: `records.proto`, `envelope.proto`, `Protocol.hpp`, `RecordMessages.hpp`, `RecordCodec.cpp`;
- `storage/`: `CMakeLists.txt`, `Reorganization.hpp`, `Reorganization.cpp`;
- `server/`: `CMakeLists.txt`, `src/CommitChanges.hpp`, `CommitChanges.cpp`, `OpenForms.hpp`, `OpenForms.cpp`, `Password.cpp`, `src/network/Session.hpp`, `Session.cpp`, `Replies.hpp`, `Replies.cpp`, `Notifications.hpp`;
- `client/`: `Requests.hpp`, `Requests.cpp`, `ServerConnection.hpp`, `ServerConnection.cpp`, `AsyncConnection.hpp`, `AsyncConnection.cpp`, `Drafts.hpp`, `Drafts.cpp`, `Workspace.hpp`, `Workspace.cpp`, `Console.hpp`, `Console.cpp`;
- `server/tests/`: `WorkspaceTest.cpp`, `ConsoleClientTest.cpp`, `InstalledModulesTest.cpp`.

## 2. Команды и вывод

Собирает и запускает владелец. Первый прогон `asan`: прошли 148 тестов из 149, не прошёл `InfobaseTest.ConsoleClientsEditSameRecord`. Ошибка в самом тесте: `createIn` принимал за id последнее слово вывода, а после ответа на `new` напечаталось уведомление с другого терминала. Теперь id берётся из строки «Новая запись RECORD ID». После исправления владелец повторил проверку: всё зелёное.

## 3. Тесты

Было 148, стало 149.

| Тест | Что проверяет |
|---|---|
| `InfobaseTest.PostponedRecordContinuesElsewhere` | Продолжение на другом устройстве, два устройства и одна запись, чужие изменения за это время, новая запись и перезапуск программы, потерянный ответ, удаление, чужое отложенное, предел 200 |
| `InfobaseTest.ConsoleClientsEditSameRecord` | Дополнен: отложить запись с пустым обязательным полем и сохранить её с другого терминала |
| `ReleasedFormatStays` | Дополнен: таблица `platform__postponed` |
| `InfobaseTest.DevicesShareWorkspace` | Приведён к новому ответу `changeForms` |

## 4. Отклонения от задания

Нет. Вместе с правками откладывается исходный снимок записи: D-091 говорит только о правках, но без снимка не работают «перенести» и «сравнить» из D-094.

## 5. Проблемы и вопросы

- Ответ на `postpone` потерялся, а до подключения правки успели продолжить и сохранить на другом устройстве: повтор отложит их ещё раз. Данные не портятся, `resume` предупредит, что запись изменили, лишнее удаляется командой `drop`.
- Программу убили после того, как сервер отложил правки, но до его ответа: правки есть и в отложенном, и в черновике на компьютере. `postpone` из черновика тогда спросит, какие оставить.
- Посмотреть чужие для этого устройства отложенные правки, не потеряв своих, пока нельзя: чтобы открыть их, свои нужно сохранить, закрыть или отложить вместо них.
- Содержимое в базе не зашифровано, как и сами записи: его прочитает тот, у кого есть прямой доступ к PostgreSQL.
