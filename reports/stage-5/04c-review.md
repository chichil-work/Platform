# Отчёт: этап 5, подзадача 4c «Исправления после проверки кода и второй пересмотр тестов»

Промпт: [prompts/stage-5/04c-review.md](../../prompts/stage-5/04c-review.md). Дата: 2026-12-26.

## 1. Файлы

Исправления:

- `server/src/NetworkServer.hpp`, `server/src/network/Session.*` — срок `NetworkTimeouts::reply`, 10 секунд, на ответ до входа и на последний ответ перед закрытием;
- `storage/src/postgres/PostgresDialect.cpp` — при переводе текста в дату допускаются только годы 0001–9999;
- `server/src/InfobaseManager.cpp` — `create` сообщает первую ошибку, даже если удалить базу не получилось.

Тесты изменены в `kernel/tests`, `protocol/tests`, `storage/tests` и `server/tests`. `kernel/tests/VersionTest.cpp` удалён.

| Каталог | Было | Стало |
|---|---|---|
| `kernel` | 63 | 35 |
| `protocol` | 5 | 4 |
| `storage` | 33 | 21 |
| `modules/trade` | 1 | 1 |
| `server` | 44 | 41 |
| Всего под Linux | 146 | 102 |
| Всего под Windows | 69 | 40 |

Большинство тестов объединено, проверки перенесены. Удалены без переноса:

| Удалено | Почему |
|---|---|
| Сравнение `Date` и `DateTime` | сравнение создаёт компилятор (`<=>` по умолчанию) |
| `Version.MatchesProjectVersion` | сравнивал версию из CMake с ней же |
| `FieldSet.KeepsOrderAndFindsFields` | порядок и поиск полей проверяют тесты `Schema` |
| `DatabaseTest.ReadsTablesExactlyAsDescribed` | база с расхождением не открылась бы ни в одном тесте `InfobaseTest` |
| `DatabaseTest.DatabaseProtectsReferences` | ссылку в никуда и неизвестного автора проверяет `RecordStorageTest.ValidatesRecords`, внешний ключ — `PostgresDialect.BuildsTables` |
| `RecordStorageTest.SavesTablePartRowsAndOrder` | строки и порядок проверяет `SavesRowsAndRevertsToOldVersion` |

## 2. Команды и вывод

| Где | Сборки | Предупреждений | Тесты |
|---|---|---|---|
| Стенд, Ubuntu 26.04, GCC 13 и 15 | `release`, `asan` | 0 | 102 из 102 в каждой |
| Стенд, GCC 15 | `tsan` | 0 | 35 из 35, только сеть, базы и потоки |
| Windows 11, MSVC 19.52 | `windows-debug`, `windows-release` | 0 | 40 из 40 в каждой |
| Windows 11, Clang 22.1.3 | `windows-clang` | 0 | 40 из 40 |

`clang-format` 18 замечаний не выдал. `windows-release` собран в отдельном каталоге: `platform_client.exe` в обычном занят запущенным клиентом.

Новые проверки запущены на копии кода без исправлений, обе падают:

- `ReorganizationTest.ChangingTypeKeepsPreviousValues` — `infinity` остаётся в базе;
- `InfobaseTest.ClientFetches` — сервер дожидается, пока клиент сам оборвёт связь. Первый вариант проверки этого не замечал и проходил, поэтому добавлено условие: сервер остановился, пока клиент ещё ждёт.

Не проверено: Ubuntu 24.04, CI, остановка с зависшим клиентом вручную.

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

Нет.
