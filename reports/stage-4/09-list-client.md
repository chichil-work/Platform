# Отчёт: этап 4, подзадача 9 «Список: сеть и клиент»

Промпт: [prompts/stage-4/09-list-client.md](../../prompts/stage-4/09-list-client.md). Дата: 2026-12-25.

## 1. Файлы

Созданы:

- `server/src/List.hpp`, `server/src/List.cpp` — чтение части списка с правами пользователя;
- `client/src/ConsoleInput.hpp`, `client/src/ConsoleInput.cpp` — разбор набранного в консоли: часть перенесена из `Console.cpp`, `parseList` новый.

Изменены:

- `kernel/`: `RecordList.hpp`;
- `storage/`: `RecordList.hpp`, `RecordList.cpp`, `SqlDialect.hpp`, `PostgresDialect.cpp`;
- `protocol/`: `records.proto`, `envelope.proto`, `RecordMessages.hpp`, `RecordCodec.cpp`;
- `server/`: `CMakeLists.txt`, `src/network/Session.hpp`, `Session.cpp`, `Replies.hpp`, `Replies.cpp`;
- `client/`: `CMakeLists.txt`, `Requests.hpp`, `Requests.cpp`, `ServerConnection.hpp`, `ServerConnection.cpp`, `AsyncConnection.hpp`, `AsyncConnection.cpp`, `Workspace.hpp`, `Workspace.cpp`, `Console.hpp`, `Console.cpp`;
- тесты: `RecordCodecTest.cpp`, `RecordListTest.cpp`, `WorkspaceTest.cpp`, `ConsoleClientTest.cpp`, `NetworkServerTest.cpp`.

## 2. Команды и вывод

Проверено на стенде вместе с 4.10, вывод — в [отчёте 4.10](10-end-to-end.md).

## 3. Тесты

Было 142, стало 144.

| Тест | Что проверяет |
|---|---|
| `InfobaseTest.WorkspaceReadsLists` | Новый. Порядок и части, повтор запроса после обрыва, неверный запрос не рвёт связь, без права список пуст, без права на единицы виден только id; открытые списки на двух устройствах, без связи и после перезапуска сервера |
| `ConsoleInput.ParsesList` | Новый. Каждый вид условия и настройки `list`, неверный ввод |
| `RecordListTest.AppliesConditionsAndRights` | Дополнен: длинный текст приходит началом, повтор поля, 101 условие, нулевой байт в «содержит» |
| `RecordCodec.RoundTrip`, `RecordCodec.RejectsInvalidMessages` | Дополнены: запрос и часть списка |
| `InfobaseTest.ConsoleClientsEditSameRecord` | Дополнен: `list`, `more`, `open НОМЕР`, `close RECORD` |
| `InfobaseTest.ClientFetches` | Дополнен: `list` до входа — отказ |

## 4. Отклонения от задания

Нет.

## 5. Проблемы и вопросы

- Показанный список сам не обновляется, когда записи меняют другие. Для окон это нужно решить на этапе 7, записано в «Что учесть».
- Модуль заказчика не может добавить своё поле в список чужого Record. Записано к этапу 6.
