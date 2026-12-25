# Этап 4 · Подзадача 8 — Список: хранилище

## Цель

Хранилище отдаёт список записей одного Record по частям: с условиями, сортировкой и названиями вместо id в ссылках. Порядок даёт индекс, поэтому любая часть таблицы на 100 000 записей читается за миллисекунды. Сеть и консоль — следующая подзадача, 4.9.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux: Ubuntu 24.04 (GCC 13) и 26.04 (GCC 15).
- `kernel/include/platform/kernel/RecordDescriptor.hpp` — описание Record: поля, табличные части, прежние имена. `SchemaBuilder` собирает из описаний модулей `Schema` и проверяет их. `describeSchema` в `kernel/src/Schema.cpp` — текст, от которого считается отпечаток схемы.
- `storage/src/TableDefinition.cpp` — таблицы по описанию Record: `describeTables`, `fieldColumn`, служебные колонки. `storage/src/Reorganization.cpp` сравнивает их с базой и приводит базу к описанию.
- `storage/include/platform/storage/SqlDialect.hpp` — весь SQL. Реализация — `storage/src/postgres/PostgresDialect.cpp`, чтение устройства таблиц — `PostgresTransaction.cpp`.
- `AccessRights::canRead(record)` — право читать. `Connection::beginSnapshot()` — транзакция только для чтения на один момент.
- `server/src/BackupFile.cpp` и `server/proto/platform/server/backup.proto` — копия базы вместе с устройством таблиц.

## Зависимости

4.0. От 4.1–4.7 задача не зависит.

## Решения, под которые написана задача

- **D-097.** Условия через «и», одно поле сортировки, часть до 500 строк, продолжение — по значению сортировки и id последней строки, а не `OFFSET`. Условия: равно, не равно, больше, меньше, пусто, не пусто, содержит (без учёта регистра). Пустые значения всегда в конце. Общего числа строк нет. Сортировать можно по дате создания, id и полям, объявленным сортируемыми. Признак входит в отпечаток схемы. Без права чтения — пустой список.
- **D-102.** По умолчанию — созданные последними, при равных датах по id. Описание Record называет поля списка и своё представление. Со ссылкой приходит представление записи, на которую она ведёт, если её Record можно читать. В отпечаток поля списка и представление не входят.
- **D-059.** SQL строит только диалект.
- **D-098.** Одно правило — один тест, стороны правила — блоки `SCOPED_TRACE`.

## Что сделать

### Шаг 1. Описание Record

- `FieldDescriptor::sortable = false` и `RecordDescriptor::listFields`, `RecordDescriptor::presentation` — последними членами, чтобы не сломать инициализацию по порядку. `kMaxSortableLength = 500`: строка длиннее не поместится в индекс PostgreSQL.
- `SchemaBuilder::build()` проверяет каждый Record (`checkList`):
  - сортируемым не может быть ссылка, текст, строка длиннее `kMaxSortableLength` и поле табличной части;
  - поля списка есть в Record и не повторяются;
  - представление — поле этого Record, не ссылка и не текст.
- `describeSchema`: у сортируемого поля — `" sortable"` в конце строки.
- Описания: у `platform_user`, `platform_role`, `trade_unit`, `trade_warehouse`, `trade_product` представление — название, оно же сортируемое и в списке; у пользователя ещё `login`, у товара ещё `unit` в списке. У `trade_receipt` сортируемая `date`, в списке `date`, `warehouse`, `comment`, представления нет.

### Шаг 2. Запрос и ответ

`kernel/include/platform/kernel/RecordList.hpp`, только заголовок. Здесь, а не в `storage`: в 4.9 теми же типами пользуются протокол и клиент.

```cpp
inline constexpr const char* kCreatedAt = "created_at";
inline constexpr const char* kRecordId = "id";
inline constexpr std::size_t kMaxListRows = 500;

enum class Comparison { Equal, NotEqual, Greater, Less, Empty, NotEmpty, Contains };

struct ListCondition { std::string field; Comparison comparison; Value value; };
struct ListSort { std::string field = kCreatedAt; bool descending = true; };
struct ListPosition { Value value; Uuid id; };       // последняя строка части
struct ListQuery {
    std::string record;
    std::vector<std::string> fields;                 // в этом порядке придут ячейки
    std::vector<ListCondition> conditions;
    ListSort sort;
    std::optional<ListPosition> after;
    std::size_t limit = 50;                          // от 1 до kMaxListRows
    bool withDeleted = false;
};
struct ListCell { Value value; Value presentation; };
struct ListRow { Uuid id; std::int64_t version; bool deleted; DateTime createdAt; std::vector<ListCell> cells; };
struct ListPage { std::vector<ListRow> rows; std::optional<ListPosition> next; };
```

### Шаг 3. Индекс для списка

- `ColumnDefinition::sorted`: индекс по паре «колонка, id» с именем `sx_<таблица>__<колонка>`. Он есть у `created_at` каждой таблицы Record и у сортируемых полей.
- Диалект создаёт, переименовывает и удаляет его вместе с колонкой, `PostgresTransaction` читает его из базы, реорганизация добавляет и убирает. У удалённой колонки (`__deleted`) его нет. В сообщениях — «, с индексом для списка».
- Прежние сборки сервера индекс с приставкой `sx_` не замечают и базу открывают.
- `backup.proto`: `bool sorted = 11` у колонки, `BackupFile.cpp` пишет и читает его.

### Шаг 4. SQL

`ListSelect` и `SqlDialect::selectList` (комментарии — в заголовке):

- продолжение — сравнение строк: `(t.sort, t.id) < ($n, $n+1)`, при сортировке по id — только `id`;
- `ORDER BY` — сортировка и id в одну сторону: тогда один индекс годится в обе;
- строки с пустым значением сортировки читает отдельный запрос (`emptySort`): `NULLS LAST` по убыванию этот индекс не даёт;
- «не равно» — `IS DISTINCT FROM`, пустое тоже не равно; «содержит» — `strpos(lower(…), lower($n)) > 0`: знаки `%` и `_` обычные;
- представление — подзапрос `(SELECT p.title FROM … p WHERE p.id = t.unit)` в списке колонок.

### Шаг 5. `readList`

`storage/include/platform/storage/RecordList.hpp` и `storage/src/RecordList.cpp`:

```cpp
kernel::ListPage readList(Transaction&, const SqlDialect&, const kernel::Schema&,
                          const AccessRights&, const kernel::ListQuery&);
```

1. Проверить запрос, ошибка — `kernel::KernelError`: неизвестный Record или поле, размер части, несортируемое поле, значение не того типа, «содержит» не у строки или с пустым текстом, «больше» и «меньше» у ссылки и логического. Проверка — до права чтения.
2. Нет права читать Record — пустая часть.
3. Прочитать на строку больше, чем просили: по ней видно, есть ли продолжение. Сначала непустые значения сортировки, не хватило — пустые. Если продолжать с пустого, первый запрос не нужен.
4. `next` — место последней отданной строки, если есть ещё.

## Тесты

1. **`RecordListTest.PagesKeepOrderBothWays`**, новый, с PostgreSQL. Восемь товаров с одинаковыми датами, одинаковыми и пустыми ценами. По дате, id и цене, в обе стороны, частями по 1, 2, 3, 5, 8 и 9 строк — порядок тот же, что даёт сортировка в тесте. План запроса: `sx_trade_product__price` есть, `Sort` нет.
2. **`RecordListTest.AppliesConditionsAndRights`**, новый: каждое условие, несколько условий с продолжением, представление ссылки, без права на неё — только id, без права на Record — пусто, неверные запросы.
3. **`SchemaBuilder.ChecksLists`**, новый, без базы: правила шага 1.
4. Дополнить: отпечаток меняется от `sortable` (`ProtocolTest`), индекс в `PostgresDialectTest`, `TableDefinitionTest` и `ReorganizationTest` (переименование, смена типа). В `CommandLineTest` после восстановления копии сервер не находит, что перестраивать.

Тестов станет на 3 больше.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля классов — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- Протокол, сеть и клиент не менять: это 4.9.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `protocol/proto/`, `client/`, `cmake/`, `.github/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
export PLATFORM_TEST_POSTGRES="host=/var/run/postgresql"
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake --preset tsan && cmake --build --preset tsan
setarch "$(uname -m)" -R ctest --preset tsan -R 'InfobaseTest|AsyncConnection|ConnectionPool|NetworkServer|LoginAttempts'
```

Без `PLATFORM_TEST_POSTGRES` тесты с базой пропускаются молча. Сборка без предупреждений, все тесты проходят.

Замер на 100 000 товаров, медиана нескольких запросов: первая часть, глубокая часть, сортировка по названию, «содержит» без совпадений, размер индексов, время вставки с ними и без них.

## Отчёт

Сохранить в `reports/stage-4/08-list-storage.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — что проверяет каждый, сколько было и стало.
4. **Замер** — таблица.
5. **Отклонения от задания** — или «нет».
6. **Проблемы и вопросы.**
