# Этап 2 · Подзадача 16 — Чистка

## Цель

Убрать остатки шагов миграций, собрать весь SQL реорганизации и переноса колонок в диалекте (D-059), сократить тесты с PostgreSQL и ускорить их шаблонной базой (D-060). Поведение сервера для администратора не меняется.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux.
- `storage::SqlDialect` (`storage/include/platform/storage/SqlDialect.hpp`) строит SQL, реализация — `storage/src/postgres/PostgresDialect.cpp`. `Transaction::query(sql, parameters)` передаёт значения отдельно от SQL (`exec_params`), так можно выполнять и INSERT/UPDATE/DELETE.
- Сейчас SQL пишут сами `storage/src/Reorganization.cpp` (счётчики, служебные таблицы `platform__rename`, `platform__deleted`, `platform__module`, журнал изменений) и `storage/src/ColumnMove.cpp` (перенос колонки в поле), у каждого своя функция кавычек. `server/src/InfobaseManager.cpp` вставляет строку в `catalog_infobase` склейкой текста.
- Реорганизация до сих пор удаляет `platform__migration` — журнал шагов сборок до 2.10. `TableKind` и `withServiceColumns` в `TableDefinition` остались от шагов, где таблица описывалась без служебных колонок.
- Тесты с базой: `storage/tests/TestDatabase.hpp` (`DatabaseTest`, `TemporaryDatabase`), `server/tests/InfobaseTest.hpp`. `gtest_discover_tests`: каждый тест — отдельный процесс, `ctest -j` запускает их параллельно. Сейчас тестов 181.

## Зависимости

Подзадача 2.17 выполнена. 2.16 и 2.17 трогают почти разные файлы.

## Решения, под которые написана задача

- **D-059.** Текст SQL строит только диалект. Реорганизация и перенос колонки только передают его в `Transaction`. Условия (`filled`, `changedBy`, `dangling`) тоже строит диалект, вызывающий код их не склеивает. Значения для служебных таблиц — параметры, не текст в кавычках. Одна функция кавычек имени: `SqlDialect::quoteName`. Цитирование pqxx внутри `postgres/` — тоже часть реализации диалекта, его не трогать.
- **D-060.** Тесты с базой объединяются, если у них общая подготовка и одно правило проверяется с разных сторон. Каждая прежняя часть — в своём блоке со `SCOPED_TRACE`. Быстрые тесты без базы не объединяются. Шаблон: база с таблицами строится один раз на сервер, тест получает её копию через `CREATE DATABASE … TEMPLATE`.
- `platform__migration` больше не удаляется. Если она осталась, реорганизация её не трогает: таблицы `platform__*` служебные (`isServiceTable`).

## Что сделать

### 1. Остатки шагов

- `Reorganization.cpp`: убрать `kStepJournalTable` и удаление `platform__migration`.
- `TableDefinition`: убрать `TableKind`, поле `kind`, публичные `recordTable`, `tablePartTable`, `withServiceColumns`. Внутри `.cpp` — `recordTable(record)` и `tablePartTable(record, part)`, которые сразу строят полную таблицу: служебные колонки, затем поля, в прежнем порядке.

### 2. SQL в диалекте

Добавить в `SqlDialect`:

- `quoteName(name)`;
- служебные таблицы, значения параметрами:
  - `selectRows(table, columns, orderBy)`;
  - `updateByKeys(table, columns, keys)` — параметры: значения columns, затем keys;
  - `deleteByKeys(table, keys)` — без keys удаляет все строки;
  - вставка — уже есть `insertRow`;
- условия: `filled(column)`, `changedBy(column, conversion)`, `dangling(column, table)`;
- таблицы Record: `countRows(table, condition)`, `deleteRows(table, condition)`, `clearColumn(table, column, condition)`, `copyColumn(table, from, to)`;
- перенос (`MoveQuery{table, column, field, overwrite, value}`):
  - `moveValue(source, target)` — то, что было `convert` в `ColumnMove.cpp`: одинаковый тип — само значение, ссылка — только на существующие строки, условие `changed` с `IS TRUE`;
  - `countMove(move)` — пять счётчиков в прежнем порядке;
  - `selectMove(move, tablePart)` — строки, в которые перенос запишет значение.

Во `PostgresDialect.cpp` прежняя свободная `quoteName` переименована в `quotedName`, иначе внутри методов её закрыл бы метод `quoteName`.

Перевести на них `Reorganization.cpp`, `ColumnMove.cpp` и `catalog_infobase` в `InfobaseManager.cpp`. Время записи в служебные таблицы — параметр `toText(DateTime::now())` вместо `CURRENT_TIMESTAMP`.

### 3. Шаблонная база

- `DatabaseServer::createDatabase(name, templateDatabase = {})`: с шаблоном — `CREATE DATABASE … TEMPLATE <шаблон>`, имя шаблона проверяется как имя базы.
- `TemporaryDatabase(server, templateDatabase = {})`.
- Новый `storage/tests/TemplateDatabase.hpp`, `templateDatabase(server, tables, purpose, fill)`:
  - имя `platform_template_<hashOf(purpose и команды создания таблиц)>`;
  - всё под `pg_advisory_lock` на подключении к базе `postgres`;
  - шаблона нет — строится под временным именем, подключение закрывается, затем `ALTER DATABASE … RENAME`; при ошибке временная база удаляется;
  - к шаблону никто не подключается.
- `RecordStorageTest`: копия шаблона с таблицами тестовой схемы и двумя пользователями.

### 4. Тесты

- `TableDefinition.StepTablesHaveOnlyModuleFields` — удалить.
- `ReorganizationTest.CreatesTablesOnceAndDropsStepJournal` → `CreatesTablesOnce`, без `platform__migration`.
- Слить:

| Новый тест | Из |
|---|---|
| `DatabaseTest.CreatesConnectsAndDropsOnce` | `CreatesConnectsAndDrops`, `RejectsDuplicateDatabase`, `ReportsMissingDatabase` |
| `RecordStorageTest.ChecksVersions` | `RejectsOutdatedChanges`, `DetectsRepeatedCreationAndMissingRecord`, `EmptyChangesKeepVersion` |
| `RecordStorageTest.RequiresMandatoryFieldsExceptForDeletionMark` | `RequiresMandatoryFields`, `DeletionMarkIgnoresEmptyRequiredFields` |
| `InfobaseTest.RejectsWrongNamesAndForeignDatabase` | `RejectsDuplicateAndInvalidNames`, `DoesNotTouchUnknownDatabase`, `UpdateRequiresKnownInfobase` |
| `InfobaseTest.StartWarnsAboutDataLossAndWaits` | он же и `DataLossNeedsConfirmation`: проверка копии `- 12.50` и повторного запуска |
| `InfobaseTest.NewInfobaseHasUsersAndDemoDataOnce` | `NewInfobaseHasBuiltinUsers`, `DemoDataHasHistoryAndIsAddedOnce` |

Тестов станет 171.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`, макросы — `PLATFORM_`.
- Без расширений компилятора и отключения предупреждений.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
grep -n 'quoteName\|quoteText\|SELECT\|UPDATE \|INSERT\|DELETE\|\\"id\\"' storage/src/Reorganization.cpp storage/src/ColumnMove.cpp
grep -rn 'TableKind\|withServiceColumns\|platform__migration' storage server
```

- Сборка без предупреждений, 171 тест проходит, формат без замечаний.
- Оба `grep` ничего не находят.
- Второй запуск тестов быстрее первого: шаблон уже есть.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
