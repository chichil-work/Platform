# Этап 2 · Подзадача 10 — Реорганизация сравнением

## Цель

Сервер приводит таблицы информационной базы к описанию Record своих модулей, сравнивая описание с таблицами базы. Повысили версию сервера или понизили — это одна и та же реорганизация. Шаги миграций, их контрольные суммы и команда `draft-migration` уходят.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux.
- `kernel/` — `platform::kernel`: описания Record (`RecordDescriptor.hpp`: `FieldDescriptor`, `FieldSet`, `TablePartDescriptor`, `RecordDescriptor`), сборка схемы из модулей (`SchemaBuilder`), `Schema`.
- `storage/` — `platform::storage`, единственное место с `libpqxx`.
  - `TableDefinition.hpp`: описание таблиц без СУБД. `describeTables(schema)` даёт полные таблицы всех Record, табличных частей и журнала изменений (`platform_change`, `platform_change_value`).
  - `CompareTables.hpp`: `compareTables(schema, actual)` — расхождения таблиц базы с описанием.
  - `SqlDialect.hpp` и `postgres/PostgresDialect.cpp` строят SQL. `Transaction::readTables()` читает устройство всех таблиц базы.
  - Сейчас таблицы меняют пронумерованные шаги (`Migration.hpp`, `ApplyMigrations.hpp/.cpp`, `ValidateMigrations.*`, `MigrationStepInfo.*`), журнал шагов — таблица `platform__migration`, заготовку шага печатает `DraftMigrations.*`.
- `server/`: `InfobaseManager` создаёт и реорганизует информационные базы, список баз — в служебной базе `platform_catalog` (`catalogMigrations()`). `Configuration{schema, migrations}` — всё, что модули дают серверу (`InstalledModules.cpp`). `PlatformMigrations.cpp` создаёт `platform_user` и встроенных пользователей. `CommandLine.cpp` — команды.
- `modules/trade/server` — шаги модуля `trade` (`TradeMigrations.*`).
- Тесты с PostgreSQL работают, только если задана `PLATFORM_TEST_POSTGRES`. Сейчас тестов 199.

## Зависимости

Подзадача 09 этапа 2 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-049.** Реорганизация — приведение таблиц к описанию модулей того сервера, который открыл базу; направление смены версии не важно. Постоянный порядок в одной транзакции. Обработчики обновления у версий модулей вместо шагов. Неизменным остаётся устройство служебных таблиц реорганизации: новые сборки только добавляют в него.
- **D-051.** Подсказка о прежних именах Record, табличной части и поля; переименование записывается в базу, и старый сервер по этой записи переименовывает обратно.
- **D-053 (предложено, уточняет D-051).** В базу при каждой реорганизации записываются **все** подсказки описания, а не только применённые. Иначе базу, созданную новой версией, старая не смогла бы вернуть.
- **D-040, D-041.** Потеря данных — только после подтверждения администратора; после реорганизации таблицы сверяются с описанием.
- **Временно, до подзадачи 11.** Поле или таблица, которых нет в описании, удаляются окончательно с подтверждением по D-040 (в 11 станет мягким удалением D-050). Смена типа, при которой изменится хотя бы одно значение, закрывает базу с сообщением (в 11 — подтверждение и копия по D-052).

## Что сделать

### 1. Kernel: прежние имена

`RecordDescriptor.hpp` — последним членом `FieldDescriptor`, `TablePartDescriptor` и `RecordDescriptor`:

```cpp
// Прежние имена, от старых к новым (D-051). Не удаляются, пока есть базы со старым именем.
std::vector<std::string> previousNames = {};
```

Проверки (`KernelError`, состояние не меняется):
- `FieldSet::add`: каждое прежнее имя верное (`isValidName`), не зарезервировано, не совпадает ни с текущим, ни с прежним именем другого поля набора; имя нового поля не совпадает с прежними именами имеющихся.
- `SchemaBuilder`: прежние имена Record верные, с префиксом того же модуля, не совпадают с текущими и прежними именами других Record. Прежние имена табличной части — так же внутри Record; у части в чужом Record — с префиксом модуля. Прежние имена поля, добавленного в чужой Record (`extendRecord`, `extendTablePart`), — с префиксом модуля.

### 2. Storage: что удалить

`Migration.hpp`, `ApplyMigrations.hpp/.cpp`, `DraftMigrations.hpp/.cpp`, `MigrationStepInfo.*`, `ValidateMigrations.*`, тесты `ApplyMigrationsTest.cpp`, `MigrationValidationTest.cpp`, тесты `DraftMigrations.*` в `CompareTablesTest.cpp`. Убрать их из `CMakeLists.txt`.

`recordTable`, `tablePartTable`, `TableKind`, `withServiceColumns` остаются: ими пользуется `describeTables`. Комментарии про шаги в `TableDefinition.hpp` поправить.

### 3. Storage: `Reorganization.hpp` и `src/Reorganization.cpp`

```cpp
// Готовый SQL для одной СУБД.
struct EngineSql { DatabaseEngine engine; std::string sql; };

// Код модуля для того, что не сводится к одному полю, и для начальных данных (D-049).
// Работает с таблицами в том виде, к которому их уже привела реорганизация.
// Выполняется снова после понижения и повторного повышения версии, поэтому повторный запуск
// не должен ничего ломать.
struct UpdateHandler {
    // Версия модуля, с которой обработчик нужен.
    int version = 0;
    // kernel::isValidName.
    std::string name;
    std::function<void(Transaction&, const SqlDialect&)> run;
};
// Обработчик из готового SQL. StorageError при запуске, если варианта для СУБД нет.
UpdateHandler sqlHandler(int version, std::string name, std::vector<EngineSql> variants);

struct ModuleUpdates {
    std::string module;
    // Растёт, когда появляется обработчик. Поля меняются и без новой версии.
    int version = 1;
    std::vector<UpdateHandler> handlers = {};
};

// Прежнее имя таблицы (scope пустой) или колонки таблицы scope.
struct RenameHint {
    std::string scope;
    std::string oldName;
    std::string newName;
    friend bool operator==(const RenameHint&, const RenameHint&) = default;
};

// Всё, к чему реорганизация приводит базу.
struct Target {
    // Полные таблицы вида Plain.
    std::vector<TableDefinition> tables;
    std::vector<RenameHint> renames = {};
    // Зависимости раньше зависящих. Таблица принадлежит модулю по префиксу имени.
    std::vector<ModuleUpdates> modules = {};
};

// describeTables(schema), подсказки из previousNames и модули схемы. Модулю без ModuleUpdates
// достаётся версия 1 без обработчиков. StorageError, если в updates есть модуль не из схемы.
Target targetOf(const kernel::Schema& schema, std::vector<ModuleUpdates> updates);
// Подсказки описания. Для табличной части - все сочетания прежних и текущих имён Record и части.
std::vector<RenameHint> renameHints(const kernel::Schema& schema);

struct DataLoss {
    std::string table;
    // Пусто - удаляется вся таблица.
    std::string column;
    // Заполненных значений или строк, всегда больше нуля.
    std::int64_t count = 0;
    friend bool operator==(const DataLoss&, const DataLoss&) = default;
};

struct ReorganizationReport {
    // Что сделано, по порядку: "добавлена колонка trade_product.weight".
    std::vector<std::string> actions;
    std::vector<DataLoss> losses;
    // Расхождения после реорганизации. Не пусто - ошибка платформы.
    std::vector<TableDifference> differences;
};

// Служебные таблицы реорганизации: версии модулей и прежние имена.
inline constexpr const char* kModuleTable = "platform__module";
inline constexpr const char* kRenameTable = "platform__rename";
std::vector<TableDefinition> reorganizationTables();

// Приводит базу к target. Транзакцию фиксирует вызывающий: если losses не пуст, можно сначала
// спросить администратора. StorageError, если реорганизация невозможна; база не изменится.
ReorganizationReport reorganize(Transaction& transaction, const SqlDialect& dialect,
                                const Target& target);
```

В `TableDefinition.hpp`: `bool isServiceTable(std::string_view table) noexcept` — имя начинается с `platform__`. Такие таблицы не сверяются, не переименовываются и не удаляются. Этим же условием `CompareTables.cpp` заменяет сравнение с `kMigrationJournalTable`.

`CompareTables.hpp`: добавить `compareTables(const std::vector<TableDefinition>& expected, const std::vector<std::string>& modules, const std::vector<TableDefinition>& actual)`; прежняя перегрузка со схемой вызывает её.

**Служебные таблицы** (Plain):

| Таблица | Колонки |
|---|---|
| `platform__module` | `module` string(63) первичный ключ; `version` integer not null; `updated_at` datetime not null |
| `platform__rename` | `scope`, `old_name`, `new_name` — string(63) not null; `recorded_at` datetime not null |

**Порядок `reorganize`**, всё в переданной транзакции:

0. Проверить target: имена модулей верные и разные, `version >= 1`, версии обработчиков от 1 до версии модуля, имена обработчиков верные и разные внутри модуля, у каждого есть `run`. Затем `lockDatabase()`.
1. Служебные таблицы: нет таблицы — создать; нет колонки — добавить. Ничего в них не удалять и не менять. Если есть `platform__migration` (журнал шагов прежних сборок) — удалить, действие «удалён журнал шагов platform__migration».
2. Записать в `platform__rename` подсказки target, которых там ещё нет (D-053).
3. Прочитать `platform__rename` — это рёбра неориентированного графа имён. **Таблицы:** для каждой ожидаемой таблицы, которой нет в базе, найти в её компоненте (рёбра с пустым `scope`) таблицы базы, которых нет в описании и которые не служебные. Одна — переименовать (`dialect.renameTable`), больше одной или одна на две ожидаемые — `StorageError` с именами. Затем создать недостающие таблицы одной `createTables`.
4. **Колонки** каждой ожидаемой таблицы. Компонента колонки — по рёбрам, у которых `scope` входит в компоненту таблицы. Переименование — по тем же правилам, `dialect.renameColumn`. Затем добавить недостающие колонки. Затем различия (`ChangedColumn`):
   - `primaryKey` или `notNull` различаются — `StorageError` (бывает только у служебных колонок).
   - Значения есть. Ссылка на другой Record — `StorageError` «Колонка t.c: ссылки нельзя перевести на другую таблицу, пока в колонке есть значения». Тип различается: `dialect.changedValues(column, from, to)`; `nullopt` — `StorageError` «Колонка t.c: тип нельзя сменить, пока в колонке есть значения»; иначе посчитать строки, где условие истинно; больше нуля — `StorageError` «Колонка t.c: при смене типа изменятся значения в N строках»; ноль — сменить тип с сохранением значений.
   - Затем в любом случае снять внешний ключ и индекс, сменить тип, если он другой (без значений — `keepValues = false`, тогда годится любая пара типов), и добавить индекс и ключ по описанию. Действие «изменена колонка t.c: string(50) → string(200)» (тип и свойства — `detail::describeColumn`, перенести его из `CompareTables.cpp` в `FieldTypeText`).
5. Колонки, которых нет в описании: посчитать заполненные значения (`DataLoss`, если больше нуля), удалить. Затем таблицы модулей target, которых нет в описании и которые не служебные: посчитать строки, удалить все одной командой (`dialect.dropTables`).
6. Обработчики. Версии модулей — из `platform__module` (нет строки — 0). Для каждого модуля target по порядку: хранимая `s`, текущая `v`. `v > s` — выполнить обработчики с `s < version <= v` по возрастанию версии, в порядке списка, затем записать `v`. `v < s` — только записать `v`. Строки модулей, которых нет в target, не трогать. Ошибка обработчика — `StorageError` с модулем, версией и именем обработчика.
7. Сверка: `report.differences = compareTables(...)` с прочитанными заново таблицами.

**Журнал изменений** (если есть `platform_change_value`): переименование колонки меняет `column_name` у строк с её `table_name`; переименование таблицы меняет `table_name` в `platform_change_value` и `record` в `platform_change`. Удаление ставит пометку времени: `price (удалено 2026-12-20T14:03:05.000000Z)` (`kernel::DateTime::now().toString()`), у таблицы — так же в обоих полях.

Имена из базы могут быть любыми: в SQL их подставлять через кавычки (`"` удваивается в имени, `'` — в строке).

**Действия отчёта** (по одному на строку, на русском): «создана таблица T», «таблица A переименована в B», «добавлена колонка T.c», «колонка T.a переименована в b», «изменена колонка T.c: string(50) → string(200)», «удалена колонка T.c», «удалена таблица T», «выполнен обработчик trade 2 split_name», «версия модуля trade: 1 → 2». Если менять нечего, действий нет.

### 4. Storage: диалект

В `SqlDialect` и `PostgresDialect`:
- `renameTable(const TableDefinition& actual, const std::string& newName)`: таблица, её первичный ключ (найти по `pg_constraint`, назвать `objectName("pk", new, колонка)`), индексы и внешние ключи колонок переименовываются, чтобы старые имена освободились.
- `dropTables(const std::vector<std::string>&)` вместо `dropTable` — одна команда.
- `createIndex`, `dropIndex`, `addReference`, `dropReference` для одной колонки (имена `ix_…`, `fk_…` как сейчас, удаление — `IF EXISTS`).
- `changeColumnType(table, column, type, bool keepValues)`: `USING "c"::тип` или `USING NULL::тип`.
- `std::optional<std::string> changedValues(column, from, to)`: условие SQL «значение изменится». Без потерь в этой подзадаче поддерживаются: строка → строка или текст (`length(c) > m`), текст → строка, дробное → дробное (`c <> round(c, s) OR abs(c) >= 10^(p-s)`), целое → дробное (`abs(c) >= 10^(p-s)`), дробное → целое (`c <> trunc(c)`). Остальные пары — `nullopt`.

### 5. Server

- `Configuration{kernel::Schema schema; std::vector<storage::ModuleUpdates> modules;}`.
- `PlatformMigrations.*` → `PlatformUpdates.*`: `storage::ModuleUpdates platformUpdates()` — версия 1, обработчик `create_builtin_users` на SQL с `ON CONFLICT (id) DO NOTHING`. Таблицы журнала изменений буквально больше не описывать: их даёт `describeTables`.
- `modules/trade/server`: `TradeMigrations.*` → `TradeUpdates.*`, `storage::ModuleUpdates tradeUpdates()` — версия 1 без обработчиков.
- `InfobaseManager`: `catalogMigrations()` → `storage::Target catalogTarget()` (таблица `catalog_infobase`, модуль `catalog` версии 1). `updateTables` вызывает `reorganize` с `targetOf(schema, modules)`; `differences` не пуст — `TablesDiffer` (теперь это ошибка платформы); `losses` не пуст при `Ask` — `NeedsConfirmation`. `draftMigrations()` удалить. Служебная база: если реорганизация списка баз потеряла бы данные или разошлась с описанием — `StorageError`.
- `CommandLine`: убрать `draft-migration` и её строку справки. Вместо «выполнен шаг X» печатать действия отчёта. Потери — «таблица T, колонка C, заполнено значений: N» или «таблица T целиком, строк: N». При `TablesDiffer` — расхождения и «это ошибка платформы, сообщите разработчику», без подсказки про `draft-migration`.

### 6. Существующие базы

База, созданная сборкой 2.9, открывается сама: удаляется `platform__migration`, записываются версии модулей, обработчик `create_builtin_users` ничего не добавляет, таблицы уже совпадают.

## Тесты

Одно правило — один тест. Удалить тесты удалённого кода. Новые:

- **Kernel** (`RecordDescriptorTest` или `SchemaTest`): прежние имена проверяются — совпадение с текущим именем, чужой префикс у Record, неверное имя.
- **Storage, с PostgreSQL** (`ReorganizationTest.cpp`):
  1. Пустая база получает все таблицы; повторная реорганизация не делает ничего, служебные таблицы на месте.
  2. Переименование по подсказке Record **и** его поля в одной версии, с данными и строками журнала изменений; затем описание прежней версии (без подсказок) возвращает прежние имена, затем новая снова переименовывает. Данные и журнал на месте, старые имена индексов и ключей свободны.
  3. Два кандидата на одно имя — `StorageError`, база не изменена.
  4. Смена типа: строка длиннее и дробное в целое без дробной части — проходят, значения на месте; строка короче, чем есть значения, — `StorageError`.
  5. Поле и таблица, которых нет в описании, удаляются, потери в отчёте, в журнале изменений пометка «удалено».
  6. Обработчики: выполняются при повышении версии, не выполняются при понижении, выполняются снова после повторного повышения.
- **Server:** `InstalledModules.ReleasedFormatStays` — служебные таблицы реорганизации содержат колонки, записанные в тесте буквально (новые колонки можно добавлять), и прежние имена из выпущенного списка (сейчас пустого) всё ещё есть в `renameHints(installedModules().schema)`. Тесты `InfobaseTest` и `CommandLineTest` перевести на `Configuration`; тесты заготовки и «забытого шага» удалить.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`. Каждый заголовок начинается с `#pragma once`. Новые файлы перечислить в `CMakeLists.txt`, удалённые убрать.
- Без расширений компилятора, без отключения предупреждений. `switch` по перечислениям — по всем значениям.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`.

## Критерии приёмки

```bash
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
./build/release/bin/platform_server update-infobase demo
psql -d infobase_demo -c '\dt platform__*'
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- `demo` не пересоздаётся: `update-infobase demo` печатает «готова», удаление `platform__migration` и версии модулей. В базе есть `platform__module` и `platform__rename`, нет `platform__migration`.

## Отчёт

1. **Файлы** — созданные, изменённые, удалённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
