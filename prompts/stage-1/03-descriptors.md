# Этап 1 · Подзадача 03 — Значения, типы полей и описание Record

## Цель

Добавить универсальное значение поля и описание Record: какие у него поля, какого они типа и какие есть табличные части. Описание — источник правды для таблиц, передачи по сети и форм.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, позже добавится Windows (MSVC).
- `kernel/` — общая библиотека `platform_kernel` (алиас `platform::kernel`), она линкуется и в клиент, и в сервер. **В ней не должно быть зависимостей от БД, сети, UI и сторонних библиотек**: только стандартная библиотека C++.
- Публичные заголовки: `kernel/include/platform/kernel/*.hpp`, реализация: `kernel/src/*.cpp`, тесты: `kernel/tests/*.cpp` (GoogleTest, цель `platform_kernel_tests`). Новые файлы явно добавляй в `kernel/CMakeLists.txt` и `kernel/tests/CMakeLists.txt`.
- Пространство имён — `platform::kernel`.

- **Record** — описание сущности (справочник, документ). Один Record соответствует одной таблице в БД.
- **Табличная часть** — вложенный список строк, например товары в накладной.
- Описание живёт во время работы программы, а не только при компиляции: модули заказчиков добавляют поля в чужие Record.

## Зависимости

Подзадачи 01 и 02 выполнены: есть `KernelError`, `Uuid`, `Decimal`, `Date`, `DateTime`.

## Что сделать

### `Value.hpp`

```cpp
// std::monostate — пустое значение (NULL). Ссылка на другую запись — это её Uuid.
using Value = std::variant<std::monostate, bool, std::int64_t, Decimal, std::string, Date, DateTime, Uuid>;

bool isNull(const Value& value) noexcept;
```

### `FieldType.hpp`, `FieldType.cpp`

```cpp
enum class FieldKind { Boolean, Integer, Decimal, String, Text, Date, DateTime, Reference };

class FieldType {
public:
    static FieldType boolean();
    static FieldType integer();
    static FieldType decimal(int precision, int scale);      // 1 <= precision <= 18, 0 <= scale <= precision
    static FieldType string(std::size_t maxLength);          // 1 <= maxLength <= 10000, в символах
    static FieldType text();                                 // без ограничения длины
    static FieldType date();                                 // дата без времени
    static FieldType dateTime();                             // момент времени в UTC
    static FieldType reference(std::string targetRecord);    // имя Record, на который ссылаемся

    FieldKind kind() const noexcept;
    int precision() const noexcept;                          // 0 для других типов
    int scale() const noexcept;                              // 0 для других типов
    std::size_t maxLength() const noexcept;                  // 0 для других типов
    const std::string& targetRecord() const noexcept;        // пусто для других типов

    // Текст ошибки, если значение не подходит типу. Пустое значение подходит любому типу.
    std::optional<std::string> check(const Value& value) const;

    friend bool operator==(const FieldType&, const FieldType&) = default;
};
```

Неверные параметры фабрик — `KernelError`. Правила `check`:

- вариант `Value` должен точно соответствовать типу: `String` и `Text` — `std::string`, `Reference` — `Uuid`, остальные — одноимённые;
- `Decimal`: масштаб значения не больше `scale`, цифр в целой части не больше `precision - scale`;
- `String` и `Text`: корректный UTF-8 без нулевого байта (PostgreSQL его не хранит); длина `String` считается в символах Unicode, а не в байтах;
- `Reference`: нулевой `Uuid` не допускается, для «нет ссылки» есть пустое значение.

### `RecordDescriptor.hpp`, `RecordDescriptor.cpp`

```cpp
struct FieldDescriptor {
    std::string name;
    FieldType type;
    bool required = false;        // проверяется при сохранении записи
    std::string module;           // модуль-владелец, заполняет SchemaBuilder из подзадачи 04

    friend bool operator==(const FieldDescriptor&, const FieldDescriptor&) = default;
};

// Упорядоченный набор полей с поиском по имени.
class FieldSet {
public:
    FieldSet() = default;
    explicit FieldSet(std::vector<FieldDescriptor> fields);

    void add(FieldDescriptor field);
    const std::vector<FieldDescriptor>& all() const noexcept;
    std::size_t size() const noexcept;
    std::optional<std::size_t> indexOf(std::string_view name) const noexcept;
    const FieldDescriptor* find(std::string_view name) const noexcept;
};

struct TablePartDescriptor {
    std::string name;
    FieldSet fields;
    std::string module;
};

struct RecordDescriptor {
    std::string name;
    FieldSet fields;
    std::vector<TablePartDescriptor> tableParts;
    std::string module;

    const TablePartDescriptor* findTablePart(std::string_view partName) const noexcept;
};

// Имя Record, поля или табличной части: ^[a-z][a-z0-9_]{0,62}$
// 63 байта — предел длины имени в PostgreSQL.
bool isValidName(std::string_view name) noexcept;
```

`FieldSet::add` бросает `KernelError`, если:

- имя не проходит `isValidName`;
- поле с таким именем уже есть;
- имя зарезервировано платформой: `id`, `version`, `deleted`, `record_id`, `line_number`.

## Тесты

`FieldTypeTest.cpp`:

1. Каждая фабрика задаёт верные свойства; неверные параметры — `KernelError`.
2. `check` принимает верный вариант для каждого типа и отклоняет чужие варианты.
3. Пустое значение подходит любому типу.
4. `decimal(5, 2)`: подходят `999.99` и `1.5`, не подходят `1000` и `1.234`.
5. `string(3)`: подходит `"абв"` (6 байт), не подходит `"абвг"`; битый UTF-8 и нулевой байт отклоняются.
6. Нулевой `Uuid` для ссылки отклоняется.

`RecordDescriptorTest.cpp`:

1. Порядок полей сохраняется, `indexOf` и `find` работают, для неизвестного имени — пусто.
2. Повтор имени, неверное имя (пустое, с заглавной, с кириллицей, с цифры, 64 символа) и зарезервированное имя — `KernelError`.
3. `findTablePart` находит часть и возвращает `nullptr` для неизвестной.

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
