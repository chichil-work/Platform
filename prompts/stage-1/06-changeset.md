# Этап 1 · Подзадача 06 — ChangeSet: сбор и применение изменений

## Цель

Добавить `ChangeSet` — набор изменений одной записи. Клиент собирает его из `Record` и отправляет, сервер применяет к своей копии записи и ловит конфликты версий.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, позже добавится Windows (MSVC).
- `kernel/` — общая библиотека `platform_kernel` (алиас `platform::kernel`), она линкуется и в клиент, и в сервер. **В ней не должно быть зависимостей от БД, сети, UI и сторонних библиотек**: только стандартная библиотека C++.
- Публичные заголовки: `kernel/include/platform/kernel/*.hpp`, реализация: `kernel/src/*.cpp`, тесты: `kernel/tests/*.cpp` (GoogleTest, цель `platform_kernel_tests`). Новые файлы явно добавляй в `kernel/CMakeLists.txt` и `kernel/tests/CMakeLists.txt`.
- Пространство имён — `platform::kernel`.

- Клиент отправляет только изменения, чтобы меньше нагружать сеть.
- Две стороны могли изменить одну запись одновременно. У каждой записи есть `version`, она растёт при каждом сохранении. Если клиент менял устаревшую версию, сервер обязан отказать, а не затереть чужие данные.
- Серверу нельзя доверять содержимому `ChangeSet`: клиент может быть подменён.

## Зависимости

Подзадачи 01–05 выполнены: есть `Record`, `TablePart`, `FieldValues`, `RecordSnapshot`, `FieldValue`, тестовая схема `kernel/tests/TestSchema.hpp`.

## Решения, под которые написана задача

- Синхронизация по версиям, changeset, оптимистичные блокировки (D-005).

## Что сделать

### `ChangeSet.hpp`

```cpp
enum class RowChangeKind { Added, Modified, Removed };

struct RowChange {
    RowChangeKind kind = RowChangeKind::Modified;
    Uuid rowId;
    std::vector<FieldValue> fields;              // для Removed всегда пусто
    friend bool operator==(const RowChange&, const RowChange&) = default;
};

struct TablePartChange {
    std::string part;
    std::vector<RowChange> rows;
    std::optional<std::vector<Uuid>> order;      // полный новый порядок строк
    friend bool operator==(const TablePartChange&, const TablePartChange&) = default;
};

struct ChangeSet {
    std::string record;
    Uuid id;
    std::int64_t baseVersion = 0;                // 0 — создание новой записи
    std::optional<bool> deleted;                 // задано, только если пометка изменилась
    std::vector<FieldValue> fields;              // только изменённые; пустое значение — поле очищено
    std::vector<TablePartChange> tableParts;     // только изменённые части
    friend bool operator==(const ChangeSet&, const ChangeSet&) = default;
};

class VersionConflict : public KernelError {
public:
    VersionConflict(std::int64_t expected, std::int64_t actual);
    std::int64_t expected() const noexcept;      // baseVersion из ChangeSet
    std::int64_t actual() const noexcept;        // текущая версия записи
};
```

### Новые методы `Record`

```cpp
ChangeSet collectChanges() const;
void applyChanges(const ChangeSet& changes);
void acceptChanges(std::int64_t newVersion);
```

**`collectChanges()`**

- Порядок предсказуемый: поля — как в описании; строки — сначала `Removed` в исходном порядке, затем `Modified` и `Added` в текущем порядке.
- `order` заполняется, если состав или порядок строк отличается от исходного. Если изменились только поля строк — `order` пустой.
- Для `Added` передаются все непустые поля.

**`applyChanges()`** применяет чужой `ChangeSet` к текущей записи. Изменения попадают в текущие значения, исходные не меняются, поэтому `collectChanges()` после применения к неизменённой записи возвращает равный `ChangeSet`.

Проверки, при нарушении — `KernelError`:

- `record` и `id` совпадают с записью;
- `baseVersion` равна `version()`, иначе именно `VersionConflict`;
- сама запись ещё не изменена;
- имена полей и частей существуют и не повторяются, значения проходят `FieldType::check`;
- одна строка встречается в `rows` один раз; `Modified` и `Removed` ссылаются на существующую строку, `Added` — на новую с ненулевым id; у `Removed` нет полей;
- `order` обязателен, если есть `Added` или `Removed`, и содержит ровно все строки после изменений, каждую один раз.

Если проверка не прошла, запись остаётся ровно такой, какой была. Самый простой способ — применять к копии и в конце поменять местами.

Обязательные поля `applyChanges` не проверяет: для этого сервер вызывает `validate()`.

**`acceptChanges(newVersion)`** вызывается после успешного сохранения: текущее состояние становится исходным, версия — `newVersion`. Если `newVersion <= version()` — `KernelError`.

## Тесты

`ChangeSetTest.cpp`:

1. Изменили одно поле из нескольких — в `ChangeSet` только оно; очищенное поле передаётся пустым значением.
2. Новая запись: `baseVersion` 0, все непустые поля и строки.
3. Строки: добавление, изменение, удаление, перемещение — верные `rows` и `order`; только изменение поля — `order` пустой.
4. Полный цикл: клиент меняет копию записи, сервер применяет `ChangeSet` к своей; снимки (`toSnapshot`) обеих совпадают, а `collectChanges()` на сервере равен исходному.
5. Полный цикл для новой записи: сервер создаёт её через `Record::create(descriptor, changes.id)`.
6. Два клиента меняют версию 1: первый сохранён (`acceptChanges(2)`), второй получает `VersionConflict` с верными числами.
7. По одному тесту на каждую проверку `applyChanges`; после каждой ошибки снимок записи прежний.
8. После `acceptChanges` запись не изменена, версия новая; неверная версия — `KernelError`.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`, файлы — по имени класса. Каждый заголовок начинается с `#pragma once`.
- Публичный API из задания не менять. Если он мешает решить задачу, опиши проблему в отчёте. Приватные детали — на твоё усмотрение.
- Не использовать расширения компилятора (`__int128`, `__builtin_*`) и платформенные API: код должен собираться и в MSVC.
- Не отключать предупреждения (`#pragma`, `-Wno-...`): исправлять код.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не устанавливай системные пакеты сам: напиши в отчёте, чего не хватает и какой командой это поставить.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, всё за пределами каталога `Platform`, а также файлы, которых нет в задании.

## Критерии приёмки

Из каталога `Platform`:

```bash
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
find kernel server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- На каждый пункт раздела «Тесты» есть хотя бы один тест.

## Отчёт

Ответь строго в таком формате:

1. **Созданные и изменённые файлы** — список путей.
2. **Команды и вывод** — команды из критериев приёмки и последние строки их вывода.
3. **Тесты** — какой тест закрывает какой пункт раздела «Тесты».
4. **Отклонения от задания** — что и почему сделано иначе. Если отклонений нет, так и напиши.
5. **Проблемы и вопросы** — что не получилось или осталось неясным.
