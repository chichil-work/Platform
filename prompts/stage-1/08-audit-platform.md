# Этап 1 · Подзадача 08 — Автор и даты записи, служебный модуль platform

## Цель

Добавить каждой записи сведения о том, кто и когда её создал и последним изменил, и описать служебный модуль `platform` со встроенными пользователями.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, позже добавится Windows (MSVC).
- `kernel/` — общая библиотека `platform_kernel` (алиас `platform::kernel`), она линкуется и в клиент, и в сервер. **В ней не должно быть зависимостей от БД, сети, UI и сторонних библиотек**: только стандартная библиотека C++.
- Публичные заголовки: `kernel/include/platform/kernel/*.hpp`, реализация: `kernel/src/*.cpp`, тесты: `kernel/tests/*.cpp` (GoogleTest, цель `platform_kernel_tests`). Новые файлы явно добавляй в `kernel/CMakeLists.txt` и `kernel/tests/CMakeLists.txt`.
- Пространство имён — `platform::kernel`.
- `protocol/` — библиотека сериализации в Protobuf, зависит от Kernel.
- Автора и время определяет **сервер**: часам и данным клиента доверять нельзя. Поэтому в `ChangeSet` этих сведений нет.

## Зависимости

Подзадачи 01–07 выполнены.

## Решения, под которые написана задача

- Служебный модуль и встроенные пользователи (D-026), автор и даты записи (D-027), версия записи — пара `id` + `version` (D-028).

## Что сделать

### `RecordSnapshot.hpp`

```cpp
struct AuditInfo {
    Uuid createdBy;
    DateTime createdAt;
    Uuid updatedBy;
    DateTime updatedAt;
    friend bool operator==(const AuditInfo&, const AuditInfo&) = default;
};
```

В `RecordSnapshot` добавить `std::optional<AuditInfo> audit`: пусто у записи, которую ещё не сохраняли.

### `ChangeSet.hpp`

```cpp
// Отметка сохранения: её выдаёт сервер.
struct SaveStamp {
    std::int64_t version = 0;
    Uuid user;
    DateTime time;
};
```

### `Record`

- `const std::optional<AuditInfo>& audit() const noexcept;`
- `acceptChanges(const SaveStamp&)` вместо `acceptChanges(std::int64_t)`. Первое сохранение заполняет автора и последнего изменившего, следующие — только последнего изменившего. Нулевой `user` — `KernelError`, запись не меняется.
- `fromSnapshot`: у сохранённой записи `audit` обязателен, оба пользователя не нулевые, иначе `KernelError`.
- `toSnapshot` включает `audit`.

Зарезервировать имена полей `created_by`, `created_at`, `updated_by`, `updated_at`.

### `PlatformModule.hpp`, `PlatformModule.cpp`

```cpp
inline constexpr std::string_view kPlatformModuleName = "platform";

// Постоянные id: одинаковы во всех базах.
inline constexpr Uuid kAdministratorUserId;   // 00000000-0000-8000-8000-000000000001
inline constexpr Uuid kRegularUserId;         // ...002
inline constexpr Uuid kSystemUserId;          // ...003

struct PlatformUser {
    static constexpr std::string_view kRecordName = "platform_user";
    static constexpr FieldKey<std::string> kName{"name"};
};

struct BuiltinUser { Uuid id; std::string_view name; };
const std::array<BuiltinUser, 3>& builtinUsers() noexcept;   // Администратор, Пользователь, Система
bool isBuiltinUser(const Uuid& id) noexcept;

// Вызывается до добавления остальных модулей.
void addPlatformModule(SchemaBuilder& builder);              // platform_user: name — string(100), required
```

Паролей в `platform_user` нет: поля Record попадают в кэш клиентов.

### `protocol`

Сообщение `AuditInfo` (UUID — `bytes`, время — `sint64` микросекунд) и поле `AuditInfo audit = 7` в `RecordSnapshot`. Ошибки разбора — `ProtocolError`.

## Тесты

1. Первое сохранение заполняет все четыре поля, второе меняет только `updatedBy` и `updatedAt`.
2. `acceptChanges` с нулевым пользователем — `KernelError`, запись прежняя.
3. `fromSnapshot` без `audit` или с нулевым пользователем — `KernelError`.
4. `PlatformModuleTest.cpp`: схема содержит `platform_user`; id встроенных пользователей различны, не нулевые и равны указанным; модуль заказчика с зависимостью от `platform` добавляет своё поле в `platform_user`.
5. `audit` переживает кодирование; отсутствие `audit` сохраняется; короткий UUID и время вне границ — `ProtocolError`.
6. Прежние тесты обновлены под новый `acceptChanges` и обязательный `audit`.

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
find kernel protocol server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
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
