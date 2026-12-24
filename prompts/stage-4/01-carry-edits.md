# Этап 4 · Подзадача 1 — Перенос правок на новую версию

## Цель

В `kernel` появляются две функции. Первая сравнивает правки пользователя с новой версией записи и говорит, какие из них совпали с чужими. Вторая накладывает выбранные правки на новую версию. Сети, базы и окон в задаче нет.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- `kernel::Record` — запись в памяти: поля, строки табличных частей, пометка удаления, версия. `RecordSnapshot` — её полное состояние. `ChangeSet` — только изменённое относительно версии `baseVersion`, его строит `Record::collectChanges()`.
- Сервер отклоняет сохранение, если версия записи в базе уже другая. Сейчас клиент предлагает только открыть запись заново, и набранное теряется.
- В `ChangeSet` нет исходных значений. Поэтому функция сравнения получает ещё и исходный снимок — тот, с которого пользователь начал правку.
- Три стороны в этой задаче:

  | Имя | Что это |
  |---|---|
  | `base` | Снимок, с которого пользователь начал |
  | `mine` | `ChangeSet` пользователя относительно `base` |
  | `theirs` | Снимок, который сейчас на сервере |

- Полезное из готового кода:
  - `Record::fromSnapshot(descriptor, snapshot)` проверяет снимок и бросает `KernelError`: неверная версия, другой Record, неизвестное поле;
  - `Record::applyChanges(changes)` проверяет id, `baseVersion` и поля. `VersionConflict` — тоже `KernelError`;
  - `TablePart::addRow(id)`, `findRow(id)`, `removeRow(id)`, `moveRow(id, index)`. У `findRow` нет варианта для `const TablePart`: для неё искать по `rows()`;
  - строки сопоставляются по `Row::id()`, для `Uuid` есть `std::hash`;
  - `Value` сравнивается через `==`, пустое значение — `std::monostate`, `isNull(value)`. `Decimal` сравнивается по значению: 1.5 равно 1.50.

## Зависимости

Этап 3 завершён, код закоммичен. От других подзадач этапа 4 задача не зависит.

## Решения, под которые написана задача

- **D-094 (принято).** При конфликте у пользователя три действия:
  - «Перенести мои правки» — применить все правки без совпадений, а по совпавшим спросить;
  - «Открыть заново» — не применить ни одной;
  - «Сравнить» — применить только те, что пользователь выбрал сам.

  Все три — одна пара функций с разным набором выбранных правок. Само действие выбирает клиент, это подзадача 4.3.
- **D-005.** Сервер ничего не сливает: результат уходит ему обычным `Commit` относительно новой версии.

## Что сделать

### Шаг 1. Заголовок `kernel/include/platform/kernel/RecordEdits.hpp`

Содержимое целиком:

```cpp
#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/Value.hpp>

#include <memory>
#include <string>
#include <vector>

// Перенос правок пользователя на новую версию записи (D-094).
namespace platform::kernel {

enum class RecordEditKind {
    // Пометка удаления.
    DeletionMark,
    // Поле записи или строки.
    Field,
    // Строка, которой в новой версии нет.
    RowAdded,
    RowRemoved,
    // Порядок строк табличной части.
    RowOrder
};

// Одна правка пользователя, которой нет в новой версии записи.
struct RecordEdit {
    RecordEditKind kind = RecordEditKind::Field;
    // То же самое по-своему изменили и в новой версии: решает пользователь.
    bool clash = false;
    // Табличная часть. Пусто у пометки удаления и у поля самой записи.
    std::string part = {};
    // Нулевой, если правка не о строке.
    Uuid rowId = {};
    // Только у Field.
    std::string field = {};
    // Исходное значение, значение пользователя и значение новой версии. Только у Field и
    // DeletionMark.
    Value base = {};
    Value mine = {};
    Value theirs = {};
    // Непустые поля строки: у RowAdded - как у пользователя, у RowRemoved - как в новой версии.
    std::vector<FieldValue> row = {};
    // Только у RowOrder: все строки пользователя по порядку.
    std::vector<Uuid> order = {};

    friend bool operator==(const RecordEdit&, const RecordEdit&) = default;
};

// Правки mine, сделанные относительно base, которых нет в theirs. Правка, которую обе стороны
// сделали одинаково, не входит. base и theirs - снимки одной записи; версия theirs может быть
// любой, даже меньше: базу могли восстановить из копии. KernelError, если снимки или правки не
// подходят друг к другу или к описанию.
std::vector<RecordEdit> compareEdits(const std::shared_ptr<const RecordDescriptor>& descriptor,
                                     const RecordSnapshot& base, const ChangeSet& mine,
                                     const RecordSnapshot& theirs);

// Запись theirs, на которую наложены правки chosen - любая часть результата compareEdits с тем же
// theirs. Изменения готовой записи считаются относительно theirs. KernelError, если правку
// наложить нельзя.
Record applyEdits(const std::shared_ptr<const RecordDescriptor>& descriptor,
                  const RecordSnapshot& theirs, const std::vector<RecordEdit>& chosen);

} // namespace platform::kernel
```

### Шаг 2. `kernel/src/RecordEdits.cpp`

**`compareEdits`.** Использовать только публичный интерфейс `Record`, `TablePart` и `Row`.

1. Если `theirs.id != base.id` — `KernelError` с текстом «Record "имя": сравниваются разные записи». Имя — `base.record`.
2. Собрать три записи:
   - `original = Record::fromSnapshot(descriptor, base)`;
   - `edited = original`, затем `edited.applyChanges(mine)`;
   - `current = Record::fromSnapshot(descriptor, theirs)`.

   Остальные проверки делают эти вызовы, повторять их не нужно.
3. **Пометка удаления.** Если `edited.isDeleted() != original.isDeleted()` и `edited.isDeleted() != current.isDeleted()` — правка `DeletionMark`, в `base`, `mine`, `theirs` значения типа `bool`. `clash` всегда `false`: значений всего два.
4. **Поля записи** в порядке `descriptor->fields.all()`. Пусть `b`, `m`, `t` — значения в `original`, `edited`, `current`. Если `m != b` и `m != t` — правка `Field`, `clash = (t != b)`.
5. **Табличные части** в порядке `descriptor->tableParts`. Строки `original`, `edited` и `current` разложить по id в `std::unordered_map<Uuid, const Row*>`: частей на тысячи строк хватает, поиск перебором не годится. Для каждой части по порядку:

   1. Каждая строка `edited` по порядку:

      | Есть в `original` | Есть в `current` | Что делать |
      |---|---|---|
      | да или нет | да | Сравнить поля строки, как в пункте 4, и заполнить `part` и `rowId`. Если строки нет в `original`, все `b` пустые |
      | нет | нет | `RowAdded`, `clash = false`, в `row` — непустые поля из `edited` |
      | да | нет | Если пользователь менял хотя бы одно поле строки — `RowAdded`, `clash = true`, в `row` — непустые поля из `edited`. Не менял — ничего: строку удалили на сервере |

   2. Каждая строка `original` по порядку, которой нет в `edited`, но есть в `current`: `RowRemoved`, `clash = true`, если хотя бы одно поле в `current` отличается от `original`. В `row` — непустые поля из `current`.
   3. **Порядок.** Вспомогательная функция `isReordered(original, changed)`: взять id строк, которые есть в обеих частях, в порядке одной и в порядке другой. Порядок изменён, если эти два списка различаются. Добавление и удаление строк порядком не считается. Если `isReordered(original, edited)` и не `isReordered(original, current)` — `RowOrder`, `clash = false`, в `order` — id всех строк `edited` по порядку. Если на сервере строки тоже переставили, правки нет: остаётся серверный порядок.

Правки в результате стоят в том порядке, в котором описаны выше.

**`applyEdits`.**

1. `Record record = Record::fromSnapshot(descriptor, theirs)`.
2. Все правки, кроме `RowOrder`, в порядке списка:
   - `DeletionMark` — `setDeleted` со значением `mine`. Если в `mine` не `bool` — `KernelError`;
   - `Field` с пустым `part` — `record.set(field, mine)`;
   - `Field` строки — найти строку и `set`. Строки нет — `KernelError`;
   - `RowAdded` — `addRow(rowId)` и `set` для каждого поля из `row`. Строка встаёт в конец;
   - `RowRemoved` — `removeRow(rowId)`.
3. Затем все `RowOrder`. Счётчик `position` с нуля; для каждого id из `order`: если строка в части есть — `moveRow(id, position)` и увеличить `position`, если нет — пропустить. Строки, которых в `order` нет, сами окажутся в конце в прежнем порядке.

Ошибки повторного добавления, неизвестной части и неверного значения уже бросают `TablePart` и `Record`.

### Шаг 3. CMake

В `kernel/CMakeLists.txt` добавить `include/platform/kernel/RecordEdits.hpp` после `RecordDescriptor.hpp` и `src/RecordEdits.cpp` после `src/RecordDescriptor.cpp`. В `kernel/tests/CMakeLists.txt` — `RecordEditsTest.cpp` после `RecordDescriptorTest.cpp`.

### Шаг 4. Номер этапа в комментариях

Этап модулей стал шестым. В трёх комментариях заменить «этапе 5» и «этапа 5» на «этапе 6» и «этапа 6», больше в этих файлах ничего не менять:

- `protocol/proto/platform/protocol/server_info.proto`, строка «клиента не раздаёт (до этапа 5)». Сам формат сообщений не меняется никогда;
- `server/src/network/Session.cpp`, строка «Файлы клиента сервер начнёт раздавать на этапе 5»;
- `storage/include/platform/storage/ServerModule.hpp`, строка «На этапе 5 сюда добавятся события».

## Тесты

Новый файл `kernel/tests/RecordEditsTest.cpp`, схема — `makeTestSchema()` из `TestSchema.hpp`. Снимки строить по образцу `loadedProduct` и `loadedReceipt` из `ChangeSetTest.cpp`: версия 1, `testAudit()`. Новую версию получать так: скопировать исходную запись, изменить, `acceptChanges(stamp(2))`, `toSnapshot()`.

В тестах с накладной исходные строки — A, B, C с количеством 1, 2, 3 и пустым товаром.

1. **`DifferentFieldsDoNotClash`.** Товар «Болт», цена 10.50. Пользователь изменил `title` на «Гайка» и поставил пометку удаления, на сервере цена стала 12. Правок две — `DeletionMark` и `Field`, обе без совпадения. После `applyEdits` со всеми правками: «Гайка», цена 12, помечена. В `collectChanges()` версия `baseVersion` равна 2, поле одно — `title`.
2. **`SameFieldClashes`.** Пользователь: `title` «Гайка», `price` очищено. На сервере: `title` «Шайба», `price` 12. Обе правки с `clash`, у `title` три значения — «Болт», «Гайка», «Шайба», у `price` значение `mine` пустое. `applyEdits` с пустым списком даёт снимок, равный `theirs`, и запись без изменений (`isModified()` — `false`). `applyEdits` только с правкой `title` — «Гайка» и цена 12. Затем второй случай: обе стороны изменили `title` на «Гайка» — правок нет.
3. **`RowEditsAreCarriedOver`.** Пользователь: количество A = 10, строка B удалена, добавлена D с количеством 4. На сервере: у A заполнен товар, количество C = 30, добавлена E с количеством 5. Правки по порядку: `Field` A, `RowAdded` D, `RowRemoved` B, все без совпадения. После применения строки — A, C, E, D; у A количество 10 и товар с сервера, у C — 30.
4. **`RowClashes`.** Пользователь: количество A = 10, строка B удалена. На сервере: строка A удалена, количество B = 20. Правки: `RowAdded` A с количеством 10 в `row` и `RowRemoved` B с количеством 20 в `row`, обе с `clash`. После применения обеих строки — C, A, у A количество 10.
5. **`RowOrderIsMineUnlessServerChangedIt`.** Три случая:
   - пользователь переставил C в начало, на сервере добавлена D: правка одна — `RowOrder`, после применения — C, A, B, D;
   - пользователь переставил C в начало, на сервере B переставлена в начало: правок нет;
   - пользователь добавил D и поставил её первой: правка одна — `RowAdded`, после применения — A, B, C, D.
6. **`RejectsMismatchedInput`.** `KernelError`: у `theirs` другой `id`; у `mine` другая `baseVersion`; у `base` версия 0. `applyEdits` с правкой `Field` строки, которой в `theirs` нет, — тоже `KernelError`.

Тестов станет на 6 больше, чем `ctest` показывал до начала работы. Оба числа написать в отчёте.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- `kernel` не получает новых зависимостей.
- `Record`, `TablePart`, `FieldValues` и `ChangeSet` не менять: их публичных функций хватает.
- Лишнего не добавлять: ни текста для пользователя, ни команд консоли, ни сообщений протокола — это подзадача 4.3 и дальше.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте, а не решать самому.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `protocol/`, `storage/`, `modules/`, `server/`, `client/`, `cmake/`. Исключение — три комментария из шага 4.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний. Новые тесты PostgreSQL не требуют.
- Изменены только файлы: `kernel/CMakeLists.txt`, `kernel/tests/CMakeLists.txt` и три файла с комментариями из шага 4. Созданы: `kernel/include/platform/kernel/RecordEdits.hpp`, `kernel/src/RecordEdits.cpp`, `kernel/tests/RecordEditsTest.cpp` и отчёт.

## Отчёт

Сохранить в `reports/stage-4/01-carry-edits.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
