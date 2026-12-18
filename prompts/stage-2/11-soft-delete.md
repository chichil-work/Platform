# Этап 2 · Подзадача 11 — Мягкое удаление

## Цель

Реорганизация больше не теряет данные. Колонка или таблица с данными, которых нет в описании Record, не удаляется, а переименовывается в `имя__deleted` и возвращается, когда поле снова появится в описании. Смена типа, при которой изменятся значения, после подтверждения администратора сохраняет прежние значения копией. Окончательно удаляет только администратор командой `purge-deleted`.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux.
- `kernel/` — `platform::kernel`: описания Record (`RecordDescriptor.hpp`), сборка схемы из модулей (`SchemaBuilder.cpp`). Имена (`isValidName`) — строчные латинские буквы, цифры и одиночные подчёркивания, до 63 символов; двойное подчёркивание отделяет части составных имён: таблица табличной части — `trade_receipt__lines`.
- `storage/` — `platform::storage`, единственное место с `libpqxx`.
  - `Reorganization.hpp`, `src/Reorganization.cpp` — реорганизация сравнением (подзадача 10): класс `Reorganizer`, служебные таблицы `platform__module` и `platform__rename` (`reorganizationTables()`), подсказки о прежних именах, обработчики обновления. Сейчас колонка или таблица, которых нет в описании, удаляются окончательно (`dropColumn`, `dropTables`) и попадают в `report.losses`; смена типа, при которой изменится значение, — `StorageError`.
  - `SqlDialect.hpp`, `src/postgres/PostgresDialect.cpp` строят SQL: `changedValues`, `changeColumnType(…, bool keepValues)` и другие.
  - `TableDefinition.hpp`: `isServiceTable(name)` — имя начинается с `platform__`. `CompareTables.hpp`: `compareTables(expected, modules, actual)`.
  - Журнал изменений: `platform_change` (колонка `record`) и `platform_change_value` (`table_name`, `column_name`).
- `server/`: `InfobaseManager` реорганизует базы (`update`, `updateAll`), состояние `NeedsConfirmation` — в `losses` что-то есть, а политика `DataLossPolicy::Ask`. `CommandLine.cpp` — команды и их вывод, флаг подтверждения `--allow-data-loss`.
- Тесты с PostgreSQL работают, только если задана `PLATFORM_TEST_POSTGRES`. Сейчас тестов 175.

## Зависимости

Подзадача 10 этапа 2 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-050.** Мягкое удаление: колонка с данными становится `имя__deleted` без ссылок и индексов, пустая удаляется сразу; таблицы — так же. Удалённое сервер узнаёт по служебной таблице, а не по имени, и сверка его лишним не считает. Поле снова в описании — удалённая колонка возвращается с данными, последняя по времени. Журнал изменений идёт за именем. Окончательно удаляет `purge-deleted` с подтверждением, в журнале имя получает пометку «удалено».
- **D-052.** Смена типа: без изменений значений — на месте; иначе база закрыта с предупреждением, после подтверждения тип меняется, а прежние значения остаются копией в удалённой колонке. Таблица преобразований — в разделе «2.10–2.13 · Замысел реорганизации сравнением» документа архитектуры, она же — ниже в п. 4.
- **D-053.** Имена, связанные подсказками, — один объект.
- **D-054 (предложено, уточняет D-050 и D-052):**
  - Возвращаются только колонки и таблицы, удалённые потому, что их не было в описании. Копия прежних значений при смене типа сама не возвращается: иначе поле, удалённое и добавленное снова, получило бы значения до смены типа. Её переносит команда `move-column` (подзадача 13).
  - У удалённой таблицы снимаются ссылки и индексы, `NOT NULL` и первичный ключ остаются. У удалённой колонки снимается и `NOT NULL`.
  - Если к колонке снова добавляется ссылка (при возврате) или ссылка переводится на другую таблицу, значения без строки в таблице ссылки считаются изменёнными, как при смене типа. Для ссылки с каскадным удалением (`record_id` табличной части) такие строки удаляются: так сделало бы каскадное удаление, если бы часть не была удалена. Для обязательной колонки без каскада — `StorageError`.
  - Перевод значений из таблицы D-052 полностью делает диалект: подзадача 13 возьмёт его же.

## Что сделать

### 1. Kernel

`SchemaBuilder.cpp`, `appendTablePart`: имя табличной части и её прежние имена не могут быть `deleted` или `deleted_` с цифрами (`deleted_2`): иначе таблица части совпала бы с удалённой таблицей Record. Ошибка — `KernelError` через `fail`, как у других проверок части.

### 2. Служебная таблица удалённого

В `Reorganization.hpp`: `inline constexpr const char* kDeletedTable = "platform__deleted";`, в `reorganizationTables()` третья таблица (все колонки not null):

| Колонка | Тип | Что хранит |
|---|---|---|
| `table_name` | string(63) | таблица, где лежит удалённая колонка; для удалённой таблицы — её имя сейчас |
| `column_name` | string(63) | имя удалённой колонки сейчас; пусто — удалена таблица |
| `original_name` | string(63) | имя колонки или таблицы до удаления |
| `reason` | string(20) | `removed` — нет в описании, `type_change` — копия до смены типа |
| `deleted_at` | datetime | когда удалено |

Устройство служебных таблиц только растёт: колонки потом не менять и не удалять.

Имя удалённого: `std::string deletedName(const std::string& name, const std::function<bool(const std::string&)>& isTaken)` в `Reorganization.hpp`. Суффикс `__deleted`, затем `__deleted_2`, `__deleted_3`… — первый, при котором имя свободно. Если имя с суффиксом длиннее 63 символов, укорачивается начало: `name.substr(0, 63 - suffix.size()) + suffix`. Для таблицы занятыми считаются все таблицы базы и все таблицы описания, для колонки — все колонки её таблицы.

### 3. Реорганизация (`Reorganization.cpp`)

Порядок `run()`:

1. Служебные таблицы (как сейчас, теперь их три), подсказки.
2. Прочитать `platform__deleted` по возрастанию `deleted_at`. Строку, чьей таблицы или колонки в базе уже нет (например, её удалила сборка 2.10), удалить.
3. Переименование таблиц по подсказкам. Удалённые таблицы кандидатами не бывают.
4. **Возврат таблиц.** Для ожидаемой таблицы, которой всё ещё нет: среди удалённых таблиц с `reason = removed`, у которых `original_name` в компоненте имени (рёбра с пустым `scope`), взять последнюю по времени и переименовать в ожидаемое имя (`renameTable`). Строку удалённого убрать. Действие «возвращена таблица T из T__deleted».
5. Создание недостающих таблиц.
6. По каждой ожидаемой таблице: переименование колонок (удалённые колонки кандидатами не бывают), **возврат колонок** (как п. 4, по колонкам этой таблицы, компонента — как у переименования; `renameColumn`; действие «возвращена колонка T.c из c__deleted»), добавление, изменение (п. 4 ниже), удаление лишних (п. 5 ниже). Удалённые колонки лишними не считаются.
7. Удаление лишних таблиц (п. 5 ниже), удалённые таблицы лишними не считаются.
8. Обработчики.
9. Сверка: из прочитанных таблиц сначала убрать удалённые таблицы и удалённые колонки, затем `compareTables`.

Всякое переименование таблицы — по подсказке, при удалении и при возврате — меняет `table_name` в `platform__deleted` (у колонок этой таблицы) и в журнале изменений (`table_name`, `record`, как сейчас). Переименование, удаление и возврат колонки меняют `column_name` в журнале.

### 4. Изменение колонки

`changeColumn` вместо `StorageError` при изменении значений:

- `primaryKey` или `notNull` различаются — `StorageError`, как сейчас.
- Сколько значений изменится (`changed`), считается до изменений:
  - тип другой и к колонке добавляется ссылка (её не было или она вела в другую таблицу) — все заполненные;
  - тип другой — по `dialect.conversion(…)->changed`; `nullopt` — все заполненные;
  - тип тот же, добавляется ссылка — значения, для которых нет строки с таким `id` в таблице ссылки (`NOT EXISTS`). Если они есть, а ссылка каскадная, — это строки, которые удалятся: `losses` с пустым `kept`, копии нет. Если ссылка не каскадная, а колонка обязательная, — `StorageError` «Колонка t.c: N значений без строки в T, ссылку добавить нельзя».
- `changed > 0`: добавить колонку `deletedName(c)` с прежним типом (без ссылки, индекса и `NOT NULL`), скопировать в неё значения, записать её в `platform__deleted` с `reason = type_change`, добавить в `report.losses` `{table, column, changed, kept}`.
- Снять ссылку и индекс. Тип тот же и добавляется ссылка — значения без строки в таблице ссылки сделать `NULL`, а при каскадной ссылке удалить их строки. Тип другой — `changeColumnType` с `conversion->value` (`nullopt` — колонка станет пустой); если тип другой и добавляется ссылка — тоже пустой. Добавить индекс и ссылку по описанию.
- Действие «изменена колонка T.c: X → Y», а если сделана копия — с окончанием «, прежние значения в T.c__deleted».

`DataLoss` теперь — значения, которые изменит смена типа:

```cpp
// Значения колонки, которые изменит смена типа (D-052). Прежние остаются в колонке kept.
struct DataLoss {
    std::string table;
    std::string column;
    // Сколько значений изменится или станет пустыми, всегда больше нуля.
    std::int64_t count = 0;
    // Пусто - удалятся строки табличной части без записи-владельца.
    std::string kept;
    friend bool operator==(const DataLoss&, const DataLoss&) = default;
};
```

### 5. Удаление лишнего

- **Колонка.** Нет заполненных значений — удалить сразу (`dropColumn`), в журнале пометка «удалено», как сейчас; действие «удалена пустая колонка T.c». Есть — снять ссылку и индекс, снять `NOT NULL` (`dropNotNull`, если он был), переименовать в `deletedName`, записать в `platform__deleted` с `reason = removed`; действие «удалена колонка T.c, данные в c__deleted». В `losses` ничего не добавлять.
- **Таблица.** Нет строк — удалить сразу (все такие одной `dropTables`, после мягких), убрать строки `platform__deleted` с её `table_name`, пометка в журнале; действие «удалена пустая таблица T». Есть строки — снять ссылки и индексы всех колонок, переименовать (`renameTable`) в `deletedName`, записать с `reason = removed`; действие «удалена таблица T, данные в T__deleted».

### 6. Диалект

В `SqlDialect` и `PostgresDialect`:

```cpp
// Перевод значения колонки из типа from в тип to (D-052).
struct Conversion {
    // Выражение SQL: значение в новом типе или NULL, если оно не переводится. Ошибок не даёт.
    std::string value;
    // Условие SQL для непустого значения: оно изменится или станет пустым.
    std::string changed;
};
// nullopt - значения этой пары типов не переводятся.
virtual std::optional<Conversion> conversion(const std::string& column, const ColumnType& from,
                                             const ColumnType& to) const = 0;
// value - Conversion::value; nullopt - колонка станет пустой. Индекс и ссылка сняты заранее.
virtual std::vector<std::string> changeColumnType(const std::string& table,
                                                  const std::string& column,
                                                  const ColumnType& type,
                                                  const std::optional<std::string>& value) const = 0;
virtual std::vector<std::string> dropNotNull(const std::string& table,
                                             const std::string& column) const = 0;
```

`changedValues` удалить. Пары PostgreSQL (`c` — колонка в кавычках, `limit` — `1` и `p − s` нулей):

| Из → в | value | changed |
|---|---|---|
| строка, текст → текст | `c` | `FALSE` |
| строка, текст → строка(m) | `left(c, m)` | `length(c) > m` |
| дробное → дробное(p, s) | `CASE WHEN abs(c) < limit THEN trunc(c, s) END` | `c <> trunc(c, s) OR abs(c) >= limit` |
| целое → дробное(p, s) | `CASE WHEN abs(c::numeric) < limit THEN c END` | `abs(c::numeric) >= limit` |
| дробное → целое | `CASE WHEN abs(c) <= 9223372036854775807 THEN trunc(c) END` | `c <> trunc(c) OR abs(c) > 9223372036854775807` |
| целое → логическое | `c <> 0` | `c NOT IN (0, 1)` |
| логическое → целое | `CASE WHEN c THEN 1 ELSE 0 END` | `FALSE` |
| дата → дата и время | `(c::timestamp AT TIME ZONE 'UTC')` | `FALSE` |
| дата и время → дата | `(c AT TIME ZONE 'UTC')::date` | `(c AT TIME ZONE 'UTC')::time <> '00:00'` |
| логическое, целое, дробное, дата, uuid → текст | `c::text` | `FALSE` |
| дата и время → текст | `to_char(c AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS.US"Z"')` (как `DateTime::toString`) | `FALSE` |
| те же → строка(m) | `CASE WHEN length(t) <= m THEN t END`, `t` — текст из строк выше | `length(t) > m` |
| строка, текст → логическое, целое, дата, дата и время, uuid | `CASE WHEN pg_input_is_valid(t, 'тип') THEN t::тип END`, `t` = `btrim(c)`, тип — `boolean`, `bigint`, `date`, `timestamptz`, `uuid` | `NOT pg_input_is_valid(t, 'тип')` |
| строка, текст → дробное(p, s) | `CASE WHEN NOT pg_input_is_valid(t, 'numeric') THEN NULL WHEN abs(t::numeric) < limit THEN trunc(t::numeric, s) END` | `CASE WHEN pg_input_is_valid(t, 'numeric') THEN t::numeric <> trunc(t::numeric, s) OR abs(t::numeric) >= limit ELSE TRUE END` |
| остальные | `nullopt` | |

`pg_input_is_valid` есть с PostgreSQL 16 (в CI — Ubuntu 24.04, там 16). Проверять по типу без размера: укорачивание и переполнение ловят те же условия, что у других пар. Ветви `CASE` вычисляются по порядку, поэтому приведение невалидного текста ошибки не даёт.

`changeColumnType`: `ALTER TABLE … ALTER COLUMN … TYPE тип USING (value)::тип` или `USING NULL::тип`. `dropNotNull`: `ALTER TABLE … ALTER COLUMN … DROP NOT NULL`.

### 7. Окончательное удаление

В `Reorganization.hpp`:

```cpp
enum class DeletionReason { Removed, TypeChange };

struct DeletedObject {
    // Таблица, где лежит колонка, или сама удалённая таблица.
    std::string table;
    // Пусто - удалена таблица.
    std::string column;
    std::string originalName;
    // reason из platform__deleted: "type_change" - TypeChange, остальное - Removed.
    DeletionReason reason = DeletionReason::Removed;
    kernel::DateTime deletedAt;
    // Заполненных значений в колонке или строк в таблице.
    std::int64_t count = 0;
};
// Удалённое по platform__deleted, по возрастанию времени. Нет таблицы - пусто.
std::vector<DeletedObject> deletedObjects(Transaction& transaction, const SqlDialect& dialect);
// Удаляет всё удалённое окончательно, под lockDatabase. Возвращает, что удалено.
std::vector<DeletedObject> purgeDeleted(Transaction& transaction, const SqlDialect& dialect);
```

`purgeDeleted`: колонки удалённых таблиц отдельно не удалять — уйдут с таблицей. Колонки — `dropColumn`, таблицы — одной `dropTables`. В журнале изменений удалённое имя заменяется исходным с пометкой: `column_name` `price__deleted` → `price (удалено 2026-12-20T14:03:05.000000Z)`, у таблицы так же `table_name` и `record`. Строки `platform__deleted` удалить. Строки без объекта — как в п. 3.2.

### 8. Server

- `InfobaseManager`: `std::vector<storage::DeletedObject> deleted(const std::string& name)` (только смотрит, транзакция не фиксируется) и `std::vector<storage::DeletedObject> purgeDeleted(const std::string& name)`. Нет базы — `StorageError`, как у `update`. Комментарии `NeedsConfirmation` и `DataLossPolicy` — про смену типа, которая изменит значения.
- `CommandLine`:
  - Строка потери: «    T.c: значений: N, прежние в T.kept», а при пустом `kept` — «    T.c: строк без записи-владельца: N».
  - `NeedsConfirmation`: «ИМЯ: закрыта, реорганизация изменит значения», строки потерь, «  База пока не изменена. Прежние значения сохранятся в удалённых колонках.», «  Сделайте резервную копию и подтвердите:» и команда с `--allow-data-loss`. `Ready` с `losses`: «  Изменены значения:» и те же строки.
  - `purge-deleted ИМЯ`: нет удалённого — «ИМЯ: удалённых данных нет»; есть — «ИМЯ: удалённые данные», по строке на объект («    колонка T.c (было price), удалена 2026-12-20T14:03:05.000000Z, значений: N» или «    таблица T (была trade_unit), удалена …, строк: N»; для `TypeChange` — «(копия price до смены типа)»), затем «  Удалить окончательно. Сделайте резервную копию и подтвердите:» и команду с `--allow-data-loss`. Код 0.
  - `purge-deleted ИМЯ --allow-data-loss`: «ИМЯ: удалено окончательно» и те же строки. Код 0.
  - Справка: `purge-deleted ИМЯ` — «показать удалённые колонки и таблицы», её `--allow-data-loss` — «удалить их окончательно»; у `update-infobase` флаг — «разрешить изменение значений, о котором предупредил сервер».

## Тесты

Одно правило — один тест; переписывать прежние, а не добавлять рядом.

- **Kernel**, `SchemaBuilder.LimitsTablePartTableName`: часть `deleted` и `deleted_2` — ошибка, `deleted_rows` — нет.
- **Storage**, `ReorganizationTest.cpp`:
  - `DeletedNamesFitAndDoNotRepeat` (без базы): `price` → `price__deleted`, при занятом — `price__deleted_2`; имя из 63 символов укорачивается до 63 с суффиксом.
  - `ChangesTypeOnlyWithoutChangingValues` → `ChangingTypeKeepsPreviousValues`: строка длиннее и дробное в целое без дробной части — без копии; строка(10) → строка(5) и текст → целое с одним неразбираемым значением — `losses` с числами, в `__deleted` прежние значения, новые обрезаны или пустые; повторная реорганизация ничего не делает.
  - `DropsUndescribedColumnsAndTables` → `SoftDeletesRestoresAndPurges`: удалены поле с данными, пустое поле и таблица с данными (на неё ссылается удалённое поле) — данные в `__deleted`, пустое удалено, `losses` пуст, журнал идёт за именем, повторная реорганизация ничего не делает. Описание прежней версии — всё возвращается с данными и ссылками, журнал тоже. Снова новая — удаляется; `purgeDeleted` — колонок и таблиц нет, `platform__deleted` пуст, в журнале «price (удалено …)».
- **Server**:
  - `InstalledModules.ReleasedFormatStays`: добавить колонки `platform__deleted`.
  - `DataLossNeedsConfirmation` и `StartWarnsAboutDataLossAndWaits`: вместо удаления поля `price` — смена его типа на `string(3)`, где «12.50» не помещается.
  - Новый `CommandLine` тест `PurgeDeletedAsksThenDeletes`: поле `price` убрано из описания; `purge-deleted` без флага печатает колонку и не удаляет, с флагом — удаляет. В `RejectsWrongCommands` — `purge-deleted a --force`.

Тестов станет 177.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`. Новые файлы — в `CMakeLists.txt`.
- Без расширений компилятора и отключения предупреждений. `switch` по перечислениям — по всем значениям.
- Имена из базы в SQL — через кавычки. Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
./build/release/bin/platform_server update-infobase demo
./build/release/bin/platform_server purge-deleted demo
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- `update-infobase demo` печатает «готова» и создаёт `platform__deleted`; `purge-deleted demo` — «удалённых данных нет».

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
