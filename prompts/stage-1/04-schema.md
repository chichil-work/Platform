# Этап 1 · Подзадача 04 — Схема из модулей

## Цель

Добавить `SchemaBuilder`, который собирает описания Record из всех установленных модулей, и неизменяемую `Schema` с результатом. Модуль заказчика должен уметь добавить поле в Record базового модуля, не меняя его код.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, позже добавится Windows (MSVC).
- `kernel/` — общая библиотека `platform_kernel` (алиас `platform::kernel`), она линкуется и в клиент, и в сервер. **В ней не должно быть зависимостей от БД, сети, UI и сторонних библиотек**: только стандартная библиотека C++.
- Публичные заголовки: `kernel/include/platform/kernel/*.hpp`, реализация: `kernel/src/*.cpp`, тесты: `kernel/tests/*.cpp` (GoogleTest, цель `platform_kernel_tests`). Новые файлы явно добавляй в `kernel/CMakeLists.txt` и `kernel/tests/CMakeLists.txt`.
- Пространство имён — `platform::kernel`.

- Решение собирается из модулей слоями. Базовый модуль (например, `trade`) один на всех заказчиков. Модуль заказчика (например, `acme`) зависит от него и содержит только отличия. Базовый модуль о заказчике ничего не знает.
- Данные всех модулей лежат в одной БД, поэтому имена разных модулей не должны пересекаться.

## Зависимости

Подзадачи 01–03 выполнены: есть `FieldType`, `FieldDescriptor`, `FieldSet`, `TablePartDescriptor`, `RecordDescriptor`, `isValidName`.

## Решения, под которые написана задача

- Слои и модуль заказчика (D-020).

## Что сделать

### `Schema.hpp`, `Schema.cpp`

```cpp
struct ModuleDescriptor {
    std::string name;                         // ^[a-z][a-z0-9]{0,15}$, без подчёркиваний
    std::vector<std::string> dependencies;
};

class Schema {
public:
    const std::vector<ModuleDescriptor>& modules() const noexcept;   // в порядке добавления
    const std::vector<std::shared_ptr<const RecordDescriptor>>& records() const noexcept;
    std::shared_ptr<const RecordDescriptor> find(std::string_view name) const noexcept;  // nullptr, если нет
    std::shared_ptr<const RecordDescriptor> get(std::string_view name) const;            // KernelError, если нет

private:
    friend class SchemaBuilder;
    Schema() = default;
};
```

### `SchemaBuilder.hpp`, `SchemaBuilder.cpp`

```cpp
class SchemaBuilder {
public:
    void addModule(ModuleDescriptor module);

    void addRecord(std::string_view module, RecordDescriptor record);
    void extendRecord(std::string_view module, std::string_view record,
                      std::vector<FieldDescriptor> fields);
    void addTablePart(std::string_view module, std::string_view record, TablePartDescriptor part);
    void extendTablePart(std::string_view module, std::string_view record, std::string_view part,
                         std::vector<FieldDescriptor> fields);

    Schema build() &&;
};
```

Правила. Нарушение любого — `KernelError` с текстом, в котором названы модуль и имя:

1. Модуль добавляется после всех своих зависимостей. Повтор имени модуля или неизвестная зависимость — ошибка.
2. Все методы принимают только добавленный модуль.
3. Имя Record начинается с имени модуля и подчёркивания: `trade_product`, `acme_loyalty`. Имена Record уникальны.
4. В **своём** Record модуль называет поля и табличные части свободно: `title`, `price`.
5. В **чужом** Record новые поля и табличные части начинаются с имени добавляющего модуля: `acme_discount`. Расширять можно только Record модуля, от которого есть зависимость, прямая или через другие модули. Внутри добавленной модулем табличной части поля называются свободно; поля, добавленные в чужую часть, — с префиксом.
6. Новые поля в чужом Record или чужой табличной части не могут быть `required`: у уже существующих записей их нет.
7. `SchemaBuilder` сам заполняет `module` у Record, полей и табличных частей, значение от вызывающего игнорирует.
8. `build()` проверяет каждую ссылку (`FieldKind::Reference`), включая поля табличных частей: целевой Record существует и принадлежит модулю-владельцу поля или модулю из его зависимостей.

Если метод бросил исключение, состояние `SchemaBuilder` не меняется.

## Тесты

`SchemaTest.cpp`. Общая заготовка: модуль `trade` с `trade_unit` (`title`), `trade_product` (`title`, `price`, ссылка `unit` на `trade_unit`) и `trade_receipt` с табличной частью `lines` (`product`, `quantity`); модуль `acme`, зависящий от `trade`.

1. Схема из `trade` без `acme`: все Record и поля на месте, владелец — `trade`.
2. `acme` добавляет `acme_discount` в `trade_product`, свой `acme_loyalty`, поле `acme_batch` в строки `lines`: всё видно в схеме, владелец новых полей — `acme`, порядок полей — сначала базовые.
3. По одному тесту на нарушение каждого из правил 1–6 и 8.
4. Расширение через промежуточную зависимость: `acme` зависит от `retail`, `retail` — от `trade`.
5. После ошибки в `extendRecord` с двумя полями, из которых второе неверное, первое поле тоже не добавлено.
6. `shared_ptr` на описание остаётся рабочим после уничтожения `Schema`.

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
