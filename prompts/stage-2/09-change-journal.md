# Этап 2 · Подзадача 09 — Журнал изменений

## Цель

Сервер помнит, кто, когда и что изменил в каждой записи. Прежнюю версию записи можно получить и вернуть. Записи сохраняются пакетом: все вместе или ни одна.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, позже добавится Windows (MSVC).
- `kernel/` — библиотека `platform::kernel` без зависимостей от БД, сети и UI. `kernel::Record` — запись в памяти: поля, пометка удаления, табличные части (`TablePart`, строки `Row` с постоянным `Uuid`). `collectChanges()` даёт `ChangeSet`, `applyChanges()` применяет его, `toSnapshot()`/`fromSnapshot()` — полное состояние `RecordSnapshot`.
- `storage/` — библиотека `platform::storage`, единственное место с `libpqxx`. SQL строит `SqlDialect` (`storage/src/postgres/PostgresDialect.cpp`). `RecordStorage` читает и сохраняет записи в одной транзакции, фиксирует её вызывающий.
- У таблицы Record служебные колонки `id`, `version`, `deleted`, `created_by`, `created_at`, `updated_by`, `updated_at`, у табличной части — `id`, `record_id`, `line_number`. Их добавляет `withServiceColumns()`, в шаги модулей они не входят.
- Шаги миграций (`storage/include/platform/storage/Migration.hpp`) выполняет `applyMigrations()`. Выпущенный шаг не меняется: его контрольная сумма лежит в каждой базе, суммы закреплены тестом `InstalledModules.ReleasedStepsNeverChange`.
- Модуль `platform` (`server/src/PlatformMigrations.cpp`) создаёт `platform_user` со встроенными пользователями.
- Тесты с PostgreSQL работают, только если задана переменная `PLATFORM_TEST_POSTGRES`.

## Зависимости

Подзадача 08 этапа 2 выполнена.

## Решения, под которые написана задача

- Версию задаёт пара id + version, в таблице Record только текущее состояние, история — в журнале (D-028).
- Журнал — две служебные таблицы на все Record; при создании значения не копируются; прежняя версия получается отменой изменений; переименование поля переименовывает его и в журнале (D-045).
- Записи сохраняются пакетом с одним автором, временем и id пакета от клиента (D-046).
- Номера строк табличной части возрастают с пропусками (D-048).

## Что сделать

### 1. Пакет и возврат версии в Kernel

`ChangeSet.hpp`:

```cpp
// Изменения нескольких записей: сохраняются все вместе или ни одна.
struct Commit {
    // Создаёт клиент. По нему сервер узнает повторно присланный пакет.
    Uuid id;
    std::vector<ChangeSet> changes = {};
};
```

`Record`:

```cpp
// Делает поля, пометку удаления и строки такими, как в old, например в прежней версии записи.
// Версия и авторы не меняются: сохранение даст новую версию. KernelError, если old - другая
// запись или не подходит к описанию.
void revertTo(const RecordSnapshot& old);
```

Строки из `old`, которых нет, добавляются с их id; лишние удаляются; порядок становится как в `old`. Если `old` совпадает с исходным состоянием записи, после `revertTo` запись не изменена.

### 2. Таблицы журнала

В `TableDefinition.hpp`:

```cpp
inline constexpr const char* kChangeTable = "platform_change";
inline constexpr const char* kChangeValueTable = "platform_change_value";
// Таблицы журнала изменений в нынешнем виде (вид Plain).
std::vector<TableDefinition> changeJournalTables();
```

| Таблица | Колонка | Тип |
|---|---|---|
| `platform_change` | `id` | uuid, not null, первичный ключ |
| | `record` | text, not null — имя Record |
| | `record_id` | uuid, not null, индекс |
| | `version` | integer, not null — версия после сохранения |
| | `commit_id` | uuid, not null, индекс |
| | `changed_by` | uuid, not null, ссылка на `platform_user` |
| | `changed_at` | datetime, not null |
| `platform_change_value` | `change_id` | uuid, not null, индекс, ссылка на `platform_change` с каскадным удалением |
| | `table_name` | text, not null |
| | `row_id` | uuid — только у строк табличной части |
| | `column_name` | text, not null — поле, `deleted` или `line_number` |
| | `old_value` | text |
| | `new_value` | text |

- `describeTables()` добавляет эти таблицы в конец, если в схеме есть модуль `platform`. Так их проверяет сверка, а тестовые базы получают их вместе с остальными.
- В `PlatformMigrations.cpp` новый шаг `{2, "create_change_journal", {CreateTables{...}}}`. Колонки записаны в шаге **буквально**, не через `changeJournalTables()`: шаг не должен меняться вместе с кодом. Шаг `platform/0001` не трогать.
- В `ReleasedStepsNeverChange` добавить строку `{"platform/0002", "a4ab0367de672af0"}`. Сумма посчитана заранее по таблице выше. Если тест покажет другую, ищи отличие шага от таблицы, а не правь число.

### 3. Сохранение пакетом

`RecordStorage::save(const ChangeSet&, const Uuid&)` заменить на:

```cpp
// Сохраняет записи пакета с одним автором и временем. Возвращает новое состояние записей
// в порядке пакета. Ошибки - как раньше, а также StorageError, если у пакета нулевой id или
// одна запись встречается в нём дважды.
std::vector<kernel::Record> save(const kernel::Commit& commit, const kernel::Uuid& user);
```

- Записи обрабатываются в порядке (имя Record, id): так два пакета не ждут друг друга вечно.
- Если запись не изменилась, ни версия, ни журнал не меняются.

### 4. Запись в журнал

На каждое сохранение изменённой записи — строка в `platform_change`, её `id` — новый Uuid v7. Значения пишутся текстом, который не зависит от СУБД: `true`/`false`, целые — `std::to_string`, остальное — `toString()` типов Kernel; пустое значение — NULL. Строки в `platform_change_value`:

| Что произошло | table_name | row_id | column_name | old_value → new_value |
|---|---|---|---|---|
| Создание записи | — | — | — | ничего, значения лежат в самой записи |
| Изменено поле | таблица Record | NULL | поле | было → стало |
| Изменена пометка | таблица Record | NULL | `deleted` | было → стало |
| Добавлена строка | таблица части | id строки | `line_number` | NULL → номер |
| Удалена строка | таблица части | id строки | `line_number` и каждое непустое поле | было → NULL |
| Изменено поле строки | таблица части | id строки | поле | было → стало |
| Изменился номер строки | таблица части | id строки | `line_number` | было → стало |

**Номера строк** (D-048): идём по новому порядку; строка сохраняет прежний номер, если он больше номера предыдущей строки, иначе получает номер предыдущей плюс один. Удаление первой строки не меняет номера остальных.

### 5. История и прежние версии

```cpp
struct ValueChange {
    std::string table;
    std::optional<kernel::Uuid> rowId;
    std::string column;
    std::optional<std::string> oldValue;
    std::optional<std::string> newValue;
};
struct RecordChange {
    std::int64_t version = 0;
    kernel::Uuid commit;
    kernel::Uuid user;
    kernel::DateTime time;
    std::vector<ValueChange> values;
};

// Сохранения записи из журнала по возрастанию версии.
std::vector<RecordChange> history(std::string_view record, const kernel::Uuid& id);
// Запись в версии version. nullopt, если записи или версии нет или в журнале нет нужных
// сохранений (их сделал шаг миграции готовым SQL).
std::optional<kernel::Record> loadVersion(std::string_view record, const kernel::Uuid& id,
                                          std::int64_t version);
```

`loadVersion` берёт текущее состояние и отменяет изменения версий новее нужной. Значения разбираются по **текущему** типу поля; поля, которых больше нет, пропускаются. Автор и время последнего изменения — из строки журнала нужной версии, у версии 1 — из самой записи. Запросы к журналу строит `SqlDialect` (`selectChanges()`, `selectChangeValues()`).

### 6. Журнал и шаги миграций

После `RenameColumn` в журнале переименовывается `column_name` этой таблицы. После `DropColumn` к имени добавляется пометка шага: `price (trade/0004)`. После `DropTable` так же помечается `table_name` и `record`. Если таблиц журнала в базе нет (служебная база), ничего не делать.

## Тесты

1. `Record.RevertToRestoresSnapshot`: после правок полей, строк и пометки `revertTo` исходного снимка — запись не изменена.
2. `RecordStorageTest.CommitSavesAllOrNothing`: две записи одного пакета — одна версия журнала с одним `commit`; пакет с ошибкой во второй записи не сохраняет первую; повтор записи в пакете — `StorageError`.
3. `RecordStorageTest.HistoryKeepsEveryChange`: создание, изменение поля, пометка — три строки истории с ожидаемыми значениями.
4. `RecordStorageTest.LoadsAndRevertsOldVersion`: строки удалены, изменены, переставлены и добавлены; `loadVersion` возвращает прежние состояния, удаление первой строки не меняет номера остальных; `revertTo` + сохранение даёт новую версию со старыми значениями.
5. `DatabaseTest.ChangeJournalFollowsColumns`: переименование и удаление колонки шагом меняют `column_name` в журнале.
6. Новая строка в `ReleasedStepsNeverChange`, новые имена в `TableDefinition.EveryRecordAndTablePartHasTable`.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`. Каждый заголовок начинается с `#pragma once`. Новые файлы перечислить в `CMakeLists.txt`.
- Одно правило — один тест, на самом нижнем уровне. Тест с PostgreSQL — только если ответ зависит от СУБД.
- Без расширений компилятора и платформенных API, без отключения предупреждений.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, операции в выпущенных шагах миграций.

## Критерии приёмки

```bash
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
./build/release/bin/platform_server update-infobase demo
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- Существующая база `demo` открывается: сервер выполняет шаг `platform/0002`, создавать её заново не нужно.

## Отчёт

1. **Файлы** — созданные, изменённые, удалённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
