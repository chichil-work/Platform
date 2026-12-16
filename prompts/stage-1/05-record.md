# Этап 1 · Подзадача 05 — Запись Record и отслеживание изменений

## Цель

Добавить класс `Record`: запись в памяти со значениями полей и строками табличных частей, которая знает, что в ней изменилось. Изменения потом уйдут на сервер вместо всей записи.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, позже добавится Windows (MSVC).
- `kernel/` — общая библиотека `platform_kernel` (алиас `platform::kernel`), она линкуется и в клиент, и в сервер. **В ней не должно быть зависимостей от БД, сети, UI и сторонних библиотек**: только стандартная библиотека C++.
- Публичные заголовки: `kernel/include/platform/kernel/*.hpp`, реализация: `kernel/src/*.cpp`, тесты: `kernel/tests/*.cpp` (GoogleTest, цель `platform_kernel_tests`). Новые файлы явно добавляй в `kernel/CMakeLists.txt` и `kernel/tests/CMakeLists.txt`.
- Пространство имён — `platform::kernel`.

- Поля записи берутся из `RecordDescriptor` во время работы: модуль заказчика мог добавить свои. Прикладной код при этом обращается к своим полям через типизированные ключи, чтобы опечатку в типе ловил компилятор.

## Зависимости

Подзадачи 01–04 выполнены: есть `Uuid`, `Value`, `FieldType`, `RecordDescriptor`, `SchemaBuilder`, `Schema`.

## Что сделать

### `FieldKey.hpp`

```cpp
// T — один из вариантов Value: bool, std::int64_t, Decimal, std::string, Date, DateTime, Uuid.
// Другой T не должен компилироваться (концепт или static_assert).
template <typename T>
struct FieldKey {
    std::string_view name;
};
```

Прикладной модуль объявляет класс на каждый Record и пользуется ключами так:

```cpp
struct Product {
    static constexpr std::string_view kRecordName = "trade_product";
    static constexpr FieldKey<std::string> kTitle{"title"};
    static constexpr FieldKey<Decimal> kPrice{"price"};
};

product.set(Product::kTitle, "Болт");
std::optional<Decimal> price = product.get(Product::kPrice);
```

### `RecordSnapshot.hpp`

Полное состояние записи: в таком виде она приходит из хранилища или по сети.

```cpp
struct FieldValue {
    std::string field;
    Value value;
    friend bool operator==(const FieldValue&, const FieldValue&) = default;
};

struct RowSnapshot {
    Uuid id;
    std::vector<FieldValue> fields;
    friend bool operator==(const RowSnapshot&, const RowSnapshot&) = default;
};

struct TablePartSnapshot {
    std::string part;
    std::vector<RowSnapshot> rows;            // в порядке строк
    friend bool operator==(const TablePartSnapshot&, const TablePartSnapshot&) = default;
};

struct RecordSnapshot {
    std::string record;
    Uuid id;
    std::int64_t version = 0;
    bool deleted = false;
    std::vector<FieldValue> fields;           // пустые поля не включаются
    std::vector<TablePartSnapshot> tableParts; // пустые части не включаются
    friend bool operator==(const RecordSnapshot&, const RecordSnapshot&) = default;
};
```

### `FieldValues.hpp`, `FieldValues.cpp`

Значения одного набора полей (`FieldSet`) с отслеживанием изменений. Его используют и `Record`, и строка табличной части, чтобы не повторять код.

- Хранит для каждого поля исходное и текущее значение.
- Поле **изменено**, если текущее значение отличается от исходного. Вернули прежнее значение — поле снова не изменено.
- `get(name)`, `set(name, Value)`, типизированные `get(FieldKey<T>) -> std::optional<T>` и `set(FieldKey<T>, std::optional<T>)`. Второй аргумент типизированного `set` не должен участвовать в выводе `T` (`std::type_identity_t`), чтобы работало `set(kTitle, "Болт")`.
- `set` проверяет значение через `FieldType::check` и бросает `KernelError` с именем поля. Неизвестное имя — `KernelError`. Ключ, тип которого не совпадает с типом поля в описании, — `KernelError`.
- `changedFields() -> std::vector<FieldValue>` в порядке полей; очищенное поле входит с пустым значением.

### `TablePart.hpp`, `TablePart.cpp`

```cpp
class Row {
public:
    const Uuid& id() const noexcept;
    // get и set — как у FieldValues
};

class TablePart {
public:
    const std::string& name() const noexcept;
    std::size_t size() const noexcept;
    const std::vector<Row>& rows() const noexcept;

    Row& addRow();                                  // в конец, id — новый Uuid v7
    Row& addRow(const Uuid& id);                    // KernelError на повтор id или нулевой id
    Row* findRow(const Uuid& id) noexcept;
    void removeRow(const Uuid& id);                 // KernelError, если строки нет
    void moveRow(const Uuid& id, std::size_t index); // KernelError, если строки нет или index >= size()
};
```

Ссылки на `Row` действительны до следующего добавления, удаления или перемещения строк. Часть помнит исходный состав и порядок строк.

### `Record.hpp`, `Record.cpp`

```cpp
struct ValidationError {
    std::string path;       // "title" или "lines[2].quantity", нумерация с 1
    std::string message;    // на русском
};

class Record {
public:
    static Record create(std::shared_ptr<const RecordDescriptor> descriptor);                  // id — Uuid v7
    static Record create(std::shared_ptr<const RecordDescriptor> descriptor, const Uuid& id);  // KernelError на нулевой id
    static Record fromSnapshot(std::shared_ptr<const RecordDescriptor> descriptor, const RecordSnapshot& snapshot);

    const RecordDescriptor& descriptor() const noexcept;
    const Uuid& id() const noexcept;
    std::int64_t version() const noexcept;          // 0 — ещё не сохранена
    bool isNew() const noexcept;                    // version() == 0
    bool isDeleted() const noexcept;
    void setDeleted(bool deleted);

    // get и set — как у FieldValues

    TablePart& tablePart(std::string_view name);              // KernelError, если части нет
    const TablePart& tablePart(std::string_view name) const;

    bool isModified() const noexcept;               // новая запись изменена всегда
    std::vector<ValidationError> validate() const;  // пустые required-поля, включая строки
    RecordSnapshot toSnapshot() const;              // текущее состояние
};
```

- `fromSnapshot`: имя Record должно совпадать с описанием, версия — не меньше 1, значения — проходить `check`, имена — существовать в описании и не повторяться. Иначе `KernelError`. Отсутствующие поля пустые. Загруженная запись не изменена.
- `Record` можно копировать и перемещать; копия независима.

## Тесты

Схему для тестов собери через `SchemaBuilder`: модуль `trade` (`trade_unit`, `trade_product` с обязательным `title`, `trade_receipt` с частью `lines`) и модуль `acme` с полем `acme_discount` в `trade_product`. Вынеси её в `kernel/tests/TestSchema.hpp`, она понадобится в следующих подзадачах.

`RecordTest.cpp`:

1. Новая запись: версия 0, `isNew`, поля пустые, id не нулевой.
2. Чтение и запись по имени и по ключу, в том числе `acme_discount`.
3. Неизвестное поле, неверный тип значения, ключ с неверным типом — `KernelError`; значение при этом не меняется.
4. Изменили и вернули прежнее значение — `isModified()` снова `false`.
5. `setDeleted` делает запись изменённой, возврат — нет.
6. `validate` находит пустое обязательное поле записи и строки, путь верный.
7. `fromSnapshot(toSnapshot())` даёт такое же состояние; каждое нарушение из описания `fromSnapshot` — `KernelError`.
8. Копия записи независима от оригинала.

`TablePartTest.cpp`:

1. Добавление, поиск, удаление, перемещение; все ошибки из описания.
2. Добавили и удалили ту же строку — запись не изменена. Переместили и вернули — не изменена.
3. Изменение поля в строке делает изменённой всю запись.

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
