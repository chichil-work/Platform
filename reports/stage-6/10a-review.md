# Отчёт: этап 6, подзадача 10a «Проверка кода и документации перед поставкой»

Промпт: [prompts/stage-6/10a-review.md](../../prompts/stage-6/10a-review.md). Дата: 2026-12-28.

Пакет, который PostgreSQL отменил из-за встречной блокировки, сервер повторяет сам. Нехватка блокировок у большой базы объясняется понятным сообщением. Остатки прежних решений убраны из кода и документации.

## 1. Файлы

Исправления:

- `storage/include/platform/storage/StorageError.hpp` — исключение `Deadlock`;
- `storage/src/postgres/PostgresTransaction.cpp` — `40P01` становится `Deadlock`, нехватка блокировок — сообщением о `max_locks_per_transaction`;
- `server/src/CommitChanges.*` — до трёх попыток сохранить пакет;
- новый тест `server/tests/CommitChangesTest.cpp`.

Остатки:

- `protocol`: удалён `RecordCodec.hpp`, `RecordCodec.cpp` стал `RecordMessages.cpp` без перевода в байты, `ProtocolError` и `kMaxMessageBytes` — в `Protocol.hpp`. Соответственно изменены подключения в `client` и `server`;
- `server/src/main.cpp`: убрано предупреждение о `PLATFORM_POSTGRES`;
- номера подзадач убраны из сообщений и комментариев `server`, `storage` и `envelope.proto`;
- `CMakeLists.txt`, `.gitignore`, `.clang-tidy`, `.vscode/settings.json` и `.clang-tidy` в `platform-modules`: убраны пути, которых нет.

Тест `RecordCodec.RejectsDamagedAndTooLargeBytes` удалён вместе с кодом, который он проверял. Предел размера проверяет `MessageChannel`.

Документация: `docs/architecture.html`, `docs/admin.html`, `docs/guide.html`, `package/README.md`, `prompts/stage-7/00-plan.md`, `prompts/stage-8/00-plan.md`.

## 2. Команды и вывод

Платформа:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15 | `release`, `asan` | 0 | 117 из 117 |
| Ubuntu 26.04, GCC 15 | `tsan` | 0 | 38 из 38 |
| Ubuntu 24.04, GCC 13.3 | `release`, `asan` | 0 | 117 из 117 |
| Windows, MSVC | `windows-debug`, `windows-release` | 0 | 54 из 54 |
| Windows, Clang | `windows-clang` | 0 | 54 из 54 |

Модули с пакетами из этих сборок, вместе с `Examples.Acme`:

| Где | Пресет | Тесты |
|---|---|---|
| Ubuntu 26.04 и 24.04 | `release`, `asan` | 5 из 5 |
| Windows, MSVC | `windows-debug`, `windows-release` | 2 из 2 |

Формат чистый в обоих репозиториях. Живой сценарий каталога из 6.10 с настоящими сервером и клиентом на Ubuntu 26.04 пройден.

Новый тест без повтора падает с `deadlock detected`, с повтором прошёл 10 раз из 10.

База с тысячами картотек, Ubuntu 26.04, PostgreSQL 18, каждая третья картотека с табличной частью:

| Действие | 300 | 1000 | 3000 |
|---|---|---|---|
| `create-infobase` | 3,3 с | 15,5 с | 88 с |
| `update-infobase` без изменений | 1,0 с | 2,8 с | не измерено |
| `backup-infobase` пустой базы | 0,5 с | 1,4 с | 4,1 с |
| `run` | не измерено | не измерено | 8,5 с |
| Вход клиента | не измерено | не измерено | 0,8 с |

База на 3000 создаётся только с `max_locks_per_transaction = 512`. С обычными настройками команда отказывает с новым сообщением, базы и записи в списке после отказа нет. Замеры времени сделаны на сборке 6.10, до правок этой подзадачи; отказ проверен на новой.

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- D-134 принято владельцем 2026-12-28.
- Открытый заголовок `storage` изменился: `trade`, `acme` и другие модули нужно собрать заново. Версия протокола прежняя, 4.
- Где между 1000 и 3000 картотек кончаются блокировки при обычных настройках, не измерено.
- На сообщение о нехватке блокировок автоматического теста нет: нужна база с тысячами таблиц.
- CI не запускался. Настоящий клиент под Windows с сервером вручную не проверялся.
