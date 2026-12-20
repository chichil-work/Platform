# Этап 3 · Подзадача 1c — Резервная копия

## Цель

Команда `platform_server backup-infobase ИМЯ ФАЙЛ` пишет все таблицы информационной базы на один момент в файл платформы, не зависящий от СУБД. Есть и чтение файла с полной проверкой — на нём строится восстановление (3.1d).

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, PostgreSQL 16.
- Подзадача 3.1b: `Connection::beginSnapshot()`, `storage/include/platform/storage/TableRows.hpp` (`ValueRow`, `valueToText`/`valueFromText`, `requireKnownColumns`, `readTableRows`, `insertTableRows`).
- `server/src/InfobaseManager.*`: список баз, `existing(name)` даёт `Infobase` (имя, СУБД, база, язык). Служебная таблица версий модулей — `storage::kModuleTable` (`platform__module`: `module`, `version`, `updated_at`).
- Protobuf уже найден в корневом `CMakeLists.txt`; как генерировать код — `protocol/CMakeLists.txt`.
- Сейчас тестов 176.

## Зависимости

Подзадача 3.1b выполнена и закоммичена.

## Решения, под которые написана задача

- **D-075.** Копия — свой файл, не зависящий от СУБД. Копируется то, что есть в базе (`readTables`); колонка неизвестного типа — ошибка до создания файла. Снимок только для чтения, работает на открытой базе и на базе, которой нужно обновление: таблицы не меняются, блокировок нет. Паспорт: версия формата, версия сборки и модулей, СУБД, имя, язык, время. Пишется в `ФАЙЛ.part`, переименовывается в конце.
- Уточнение владельцу при этой подзадаче: число строк таблицы — после неё и в конце файла, а не в паспорте.

## Что сделать

1. `server/proto/platform/server/backup.proto` (пакет `platform.server.backup.v1`): `Header`, `Module`, `Column` (вид колонки строкой: `boolean`…`uuid`), `TableStart`, `Cell{is_null, text}`, `Row`, `RowBatch`, `TableEnd{rows}`, `Footer{tables, rows, crc32}`, `Frame` с `oneof`. Генерация в `server/CMakeLists.txt`, как в `protocol/`: отдельная библиотека, `SYSTEM`-заголовки, без строгих предупреждений; `platform_server_core` линкуется с ней `PRIVATE`.
2. `server/src/BackupFile.hpp/.cpp`:
   - файл: `PLATFORM-BACKUP\n`, затем `Frame` подряд, перед каждым длина — 4 байта от младшего; часть не больше 256 МиБ, строки — частями около 4 МиБ текста;
   - CRC-32 (IEEE, своя таблица, без новых зависимостей) всех байтов до `footer`;
   - `BackupWriter(path, header)`: `BackupError`, если файл есть; пишет `path.part` с правами 600 с самого создания (`umask`); `beginTable`, `writeRows`, `finish()` → `BackupContents` (паспорт, таблицы с числом строк, всего строк, размер); без `finish()` — `.part` удаляется;
   - `readBackup(path, onRows)`: проверяет начало, версию формата (новее `kBackupFormat` — «сделана более новой сборкой»), порядок частей, число значений в строке, число строк таблиц и итог, контрольную сумму, отсутствие данных после конца. Любая ошибка — `BackupError` «Копия … повреждена или не дописана: …».
3. `Transaction::lockForReading(tables)`: в PostgreSQL `LOCK TABLE … IN ACCESS SHARE MODE` — снимок не увидит пустой таблицу, которую перестроили после его начала (`ALTER COLUMN … TYPE`).
4. `InfobaseManager::backup(name, file)`: `existing`, имена таблиц из обычной транзакции, `beginSnapshot`, `lockForReading(имена)` до первого запроса, `readTables` (другой набор таблиц — `StorageError` «изменились во время копии»), `requireKnownColumns` по всем таблицам, версии модулей из `platform__module` тем же снимком, `BackupWriter`, `readTableRows` по 1000 строк.
5. Команда `backup-infobase ИМЯ ФАЙЛ`: «Копия информационной базы ИМЯ записана в ФАЙЛ», ниже «таблиц: N, строк: M, РАЗМЕР». Размер меньше мегабайта — в КБ с округлением вверх (та же функция и для `drop-infobase`). Справка — строка команды и описание.

## Тесты

- `InfobaseTest.BackupInfobaseWritesCheckedFile` (`CommandLineTest.cpp`): база с товаром, копия при `openAll(1)` — код 0; нет `.part`; права 600; `readBackup` — паспорт (имя, `ru-RU`, `postgresql`, версия сборки, модули), строка «Болт», размер; повторная копия в тот же файл — код 1, «уже есть», прежняя цела; обрезанный файл, файл с изменённым байтом и не копия — `BackupError`.
- В `RejectsWrongCommands` — `backup-infobase a` и `backup-infobase a f --force`.

Тестов станет 177.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- Без новых библиотек.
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
- `grep -rn 'pg_' server/src` ничего не находит.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
