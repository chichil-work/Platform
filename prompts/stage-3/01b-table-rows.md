# Этап 3 · Подзадача 1b — Чтение и запись строк таблиц потоком

## Цель

Storage умеет прочитать все строки любой таблицы базы частями на один момент времени и записать их в другую базу, в значениях платформы, а не в тексте СУБД. На этом строятся резервная копия (3.1c) и восстановление (3.1d).

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, PostgreSQL 16.
- `storage/include/platform/storage/`: `Connection` (подключение, `begin()`), `Transaction` (`query`, `readTables()` — все таблицы базы как `TableDefinition`, `checkReferences()`), `SqlDialect` (SQL для СУБД, `selectRows`, `insertRow`, `fromText`/`toText` — перевод между текстом СУБД и `kernel::Value` по `ColumnKind`).
- `storage/src/ValueText.*`: `valueText(Value)` и `parseValueText(text, FieldType)` — текст платформы для журнала изменений (`Decimal`, `Date`, `DateTime`, `Uuid` из kernel, `toString`/`parse`).
- Внешние ключи создаются `DEFERRABLE INITIALLY DEFERRED`; значений по умолчанию, identity, UNIQUE и CHECK в таблицах платформы нет.
- Сейчас тестов 175.

## Зависимости

Подзадача 3.1a выполнена и закоммичена.

## Решения, под которые написана задача

- **D-075.** Копия — свой файл платформы, не зависящий от СУБД. Копируется то, что есть в базе (`readTables`), а не описание схемы; колонка неизвестного типа (`ColumnKind::Other`) — ошибка. Снимок только для чтения на один момент. Значения — в тексте платформы.
- **D-059.** SQL — только в `storage/src/postgres/`.

## Что сделать

1. `Connection::beginSnapshot()`: транзакция `REPEATABLE READ, READ ONLY`. В PostgreSQL — `PostgresTransaction` с режимом `Mode::Snapshot`, первой командой `SET TRANSACTION ISOLATION LEVEL REPEATABLE READ, READ ONLY`. Блокировок не берёт. В `FakeConnection` (`server/tests/ConnectionPoolTest.cpp`) — заглушка.
2. `Transaction::queryInBatches(sql, batchSize, consume)`: строки частями. В PostgreSQL — `DECLARE platform_batches NO SCROLL CURSOR FOR …`, `FETCH FORWARD n`, `CLOSE`. `batchSize == 0` — `StorageError`.
3. `SqlDialect::insertRows(table, columns, rowCount)` — один `INSERT … VALUES (…), (…)` с параметрами подряд; `maxParameters()` — 65535 для PostgreSQL.
4. `parseValueText(text, ColumnKind)` в `ValueText`; вариант с `FieldType` переводит тип поля в вид колонки (ссылка — `Uuid`) и вызывает его. `Other` — `StorageError`. Текст ошибки общий: «Значение "…" не подходит к типу».
5. Новый `storage/include/platform/storage/TableRows.hpp` (+ `src/TableRows.cpp`, в CMake):
   - `ValueRow` = `std::vector<kernel::Value>` по порядку колонок;
   - `valueToText`, `valueFromText(text, ColumnKind)` — через `ValueText`;
   - `requireKnownColumns(table)` — `StorageError` «Колонка t.c типа, которого нет в платформе: таблицу не перенести»;
   - `readTableRows(transaction, dialect, table, batchSize, consume)` — `selectRows` по всем колонкам, порядок по первичному ключу (без него — по всем колонкам), `queryInBatches`, перевод `dialect.fromText`;
   - `insertTableRows(transaction, dialect, table, rows)` — пакеты не больше `min(1000, maxParameters / колонок)` строк, `dialect.toText`, проверка числа значений в строке.

## Тесты

Один тест `storage/tests/TableRowsTest.cpp`, `TableRowsTest.CopiesBaseThroughSnapshot`: база из `makeTestSchema()` через `reorganize`, строки во всех видах колонок (NULL, кавычки, перевод строки, крайние даты), журнал изменений. Снимок; после его начала другое подключение меняет строку. Копия: `createTables(readTables())`, `readTableRows` частями по 2 → `insertTableRows`, `checkReferences`. Проверить: таблицы копии равны, строки равны (кроме изменённой после снимка — в копии прежнее значение), `reorganize` на копии ничего не делает, `valueFromText(valueToText(v))` даёт то же значение, таблица с колонкой `point` не проходит `requireKnownColumns`.

Тестов станет 176.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- Без `stream_from`/`stream_to` libpqxx: часть их конструкторов устарела, а сборка без предупреждений.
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
- `grep -rn 'DECLARE\|FETCH' storage/src --include=*.cpp` находит только `storage/src/postgres/`.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
