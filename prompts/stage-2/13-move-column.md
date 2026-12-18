# Этап 2 · Подзадача 13 — Перенос данных из удалённых колонок

## Цель

Реорганизация не удаляет колонки с данными, а переименовывает их в `*__deleted` (D-050), при смене типа сохраняет копию прежних значений (D-052). Администратору нужны две команды:

- `platform_server deleted-columns ИМЯ` — удалённые колонки и поля, куда их можно перенести;
- `platform_server move-column ИМЯ ТАБЛИЦА КОЛОНКА ПОЛЕ` — сколько значений перенесётся как есть, сколько изменится, сколько не переведётся; с `--allow-data-loss` — перенос.

Перенос — обычное сохранение записей одним пакетом от имени Системы: растут версии, изменения попадают в журнал.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux.
- `kernel/`: `Record` (`set(name, value)`, `tablePart(name).findRow(id)`, `Row::set`, `collectChanges()`), `Schema::records()`, `tablePartTableName(record, part)`, `FieldSet::find`, `FieldSet::all`, `kSystemUserId` в `PlatformModule.hpp`.
- `storage/`:
  - `Reorganization.hpp` — `deletedObjects(transaction, dialect)` (реестр `platform__deleted`: таблица, колонка, прежнее имя, причина `Removed`/`TypeChange`, время, число значений), `targetOf(schema, {})` — таблицы, какими они должны быть.
  - `SqlDialect.hpp` — `conversion(column, from, to)`: выражение значения в новом типе (NULL, если не переводится) и условие «изменится»; `fromText(text, kind)`.
  - `Transaction::readTables()` — таблицы базы, как они есть.
  - `RecordStorage.hpp` — `load`, `save(commit, user)`; `save` проверяет обязательные поля (`ValidationFailed`), кроме смены одной пометки удаления (D-047).
  - `src/FieldTypeText.hpp` — `detail::fieldTypeText(column)` для сообщений.
- `server/`: `InfobaseManager` (`update`, `existing`, `configuration_.schema`), `CommandLine.cpp` (`printStatus`, `kAllowDataLoss`, команды `purge-deleted` и `add-demo-data` — образец).
- Тесты с PostgreSQL работают, только если задана `PLATFORM_TEST_POSTGRES`. Фикстура `server/tests/InfobaseTest.hpp`. Сейчас тестов 178.

## Зависимости

Подзадачи 12 и 14 этапа 2 выполнены и закоммичены.

## Решения, под которые написана задача

- **D-050, D-052.** Удалённое лежит в `*__deleted` и в реестре; значения переносятся в новые поля по команде администратора.
- **D-057 (принято).** Подсказки полей вместо «добавлено той же реорганизацией», которое база не хранит: поле той же таблицы, в тип которого значения переводятся; первым — поле, чьей копией служит колонка при смене типа, затем пустые поля, затем похожие по имени (расстояние Левенштейна). Перенос:
  - по умолчанию только в пустые поля — заполненное после реорганизации не затирается;
  - с `--overwrite` — и в заполненные поля, где значение другое: так копия при смене типа восстанавливает своё поле; прежнее значение остаётся в журнале;
  - значения, которые не переводятся, и ссылки на несуществующие записи не переносятся;
  - обязательные поля при переносе не проверяются: запись могла быть неполной и до него;
  - удалённая колонка остаётся до `purge-deleted`; повторный перенос ничего не меняет.
- Колонки табличных частей переносятся изменением строк; колонки удалённых таблиц не предлагаются.

## Что сделать

### 1. RecordStorage

`enum class RequiredFields { Check, Skip }`; `save(commit, user, RequiredFields required = Check)`, `Skip` отключает проверку обязательных полей.

### 2. storage/ColumnMove.hpp, src/ColumnMove.cpp (в CMakeLists.txt)

- `FieldCandidate { field; filled }`, `DeletedColumn { DeletedObject column; std::vector<FieldCandidate> fields; }`.
- `deletedColumns(transaction, dialect, schema)` — удалённые колонки таблиц Record и табличных частей, у каждой до трёх полей в порядке D-057.
- `ColumnMove { table; column; field; bool overwrite = false; }`, `MoveCounts { asIs; changed; overwritten; notConverted; filled; records; }`.
- Строки, куда пишет перенос: значение переводится, а поле пусто или, с `overwrite`, `IS DISTINCT FROM` значения.
- Перевод: тот же тип — значение как есть, иначе `dialect.conversion`; у поля-ссылки значение без записи в её таблице — NULL (`CASE WHEN EXISTS ...`). Условие «изменится» оборачивается в `(...) IS TRUE`.
- `planMove` — одним `SELECT` по строкам с непустой колонкой: перенесутся как есть, изменятся, из них перезапишут заполненное поле, не переводятся, остальные (поле заполнено или с тем же значением). `StorageError`: таблица не из схемы; колонка не в реестре удалённого; нет поля; значения не переводятся.
- `moveColumn` — строки, куда пишет перенос; записи (`record_id` у табличной части) грузятся `load`, значение — `fromText` в тип поля, все изменения — один `Commit` (`Uuid::generateV7()`), `save(commit, user, Skip)`. `records` — сколько записей сохранено.

### 3. Server

- `InfobaseManager::deletedColumns(name)` и `moveColumn(name, move, policy)`: `Ask` — `planMove`, `Allow` — `lockDatabase()`, `moveColumn` от `kSystemUserId`, `commit`.
- Команды в справке и `runCommand`. Обе сначала `update(name, Ask)` и `printStatus`, не `Ready` — код 1.

```
demo: удалённые колонки
    trade_product.price__deleted (было price), значений: 1
        cost: пусто
      перенести: platform_server move-column demo trade_product price__deleted cost
```

При смене типа — `(копия price до смены типа)`. Нет полей — `подходящих полей нет`. Нет колонок — `demo: удалённых колонок нет`.

```
demo: перенос trade_product.price__deleted → cost
    перенесутся как есть: 1
    изменятся при переводе типа: 0
    не переводятся, не переносятся: 0
    поле уже заполнено, не трогается: 0
  Записи сохранятся от имени Системы: вырастут версии, изменения попадут в журнал.
  Подтвердите:
    platform_server move-column demo trade_product price__deleted cost --allow-data-loss
```

Флаги `--overwrite` и `--allow-data-loss` — в любом порядке, каждый не больше раза. С `--overwrite` после «изменятся» строка `    из них перезапишут заполненное поле: N`, последняя строка чисел — `    в поле то же значение, не трогается: N`, к команде подтверждения добавляется `--overwrite`, а если N больше нуля — фраза о прежних значениях в истории записей. Без `--overwrite` и с заполненными полями — `  Перезаписать заполненные: добавьте --overwrite`. В `deleted-columns`, если лучшее поле заполнено, в команде переноса — `--overwrite`.

Переносить нечего — вместо двух последних блоков `  Переносить нечего`. После переноса:

```
demo: перенесено значений: 1, изменено записей: 1
  Колонка trade_product.price__deleted осталась, удалить: platform_server purge-deleted demo
```

## Тесты

- `RejectsWrongCommands`: `{"deleted-columns"}`, `{"move-column", "a", "t", "c"}`, `{"move-column", "a", "t", "c", "f", "--force"}`.
- `CommandLineTest`, новый `MoveColumnAsksSavesAndOverwrites`: товар с `price`, новая версия без `price`, с `cost`; список, вопрос (поле пусто), перенос (`cost` 12.50, версия 2, одна строка журнала о `cost`), повтор — «уже заполнено: 1» и «Переносить нечего»; `cost` = 99 вручную, с `--overwrite` — «перезапишут заполненное поле: 1», после подтверждения `cost` 12.50, версия 3.
- `RejectsWrongCommands`: ещё `--overwrite` дважды.

Тестов станет 179.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`. Новые файлы — в `CMakeLists.txt`.
- Без расширений компилятора и отключения предупреждений. Не вставляй в начало `std::vector` из структур с векторами через `insert`.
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

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
