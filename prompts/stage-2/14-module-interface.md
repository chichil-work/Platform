# Этап 2 · Подзадача 14 — Record в отдельных файлах

## Цель

Каждый Record описан в своих файлах, а модуль — класс с интерфейсом. Сервер обходит модули циклом и сам собирает из них схему, обновления и демо-данные. Новый Record теперь — два файла в папках `records` и больше ничего: список Record модуля собирает CMake. Поведение сервера и таблицы в базах не меняются.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux.
- `kernel/` — `platform::kernel`:
  - `RecordDescriptor.hpp` — `RecordDescriptor`, `FieldSet`, `FieldDescriptor`, `TablePartDescriptor`. `FieldKey.hpp` — `FieldKey<T>` с полем `name`.
  - `SchemaBuilder.hpp` — `addModule(ModuleDescriptor)`, `addRecord(module, RecordDescriptor)`, `extendRecord`, `addTablePart`, `extendTablePart`, `build() &&`. Зависимости модуля добавляются раньше него; ссылки между Record проверяет `build`, поэтому порядок Record внутри модуля любой.
  - `PlatformModule.hpp`, `src/PlatformModule.cpp` — служебный модуль: `kPlatformModuleName`, встроенные пользователи (`kAdministratorUserId` и другие, `builtinUsers`, `isBuiltinUser`), `struct PlatformUser` (имя Record и ключ `kName`) и `addPlatformModule(builder)`.
- `modules/trade/`:
  - `shared/` (`platform::trade`): `TradeModule.hpp` — `kTradeModuleName`, структуры `Unit`, `Product`, `Receipt` (с вложенной `Receipt::Line`) с именами и ключами полей; `TradeModule.cpp` — `addTradeModule(builder)` описывает все три Record.
  - `server/` (`platform::trade_server`): `TradeUpdates.hpp/.cpp` — `tradeUpdates()`; `TradeDemoData.hpp/.cpp` — `tradeDemoData(schema)`.
  - `tests/TradeModuleTest.cpp` — ключи совпадают с описаниями.
- `storage/`: `Reorganization.hpp` — `ModuleUpdates { module, version, handlers }`; `RecordStorage.hpp` — `AuthoredCommit { user, commit }`.
- `server/src/`: `PlatformUpdates.hpp/.cpp` — `platformUpdates()`; `InstalledModules.cpp` — `installedModules()` вызывает `addPlatformModule`, `addTradeModule` и собирает `Configuration { schema, modules, demoData }` (`InfobaseManager.hpp`).
- Где ещё вызывается `addPlatformModule`: `kernel/tests/PlatformModuleTest.cpp`, `storage/tests/TestSchema.hpp`, `storage/tests/ReorganizationTest.cpp`, `server/tests/InfobaseTest.hpp` (`productSchema`).
- Тесты с PostgreSQL работают, только если задана `PLATFORM_TEST_POSTGRES`. Сейчас тестов 178.

## Зависимости

Подзадача 12 этапа 2 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-055.** Каждый Record — в своих `.hpp` (имя и ключи полей) и `.cpp` (описание). Модуль — класс с интерфейсом: общая часть `kernel::Module`, серверная `storage::ServerModule`. Сервер обходит модули циклом. Самостоятельной регистрации (глобальный объект в каждом `.cpp`) нет: из статической библиотеки такой файл молча выпадает при компоновке, и реорганизация сочла бы таблицу лишней.
- **D-056.** Уточняет D-055. Record модуля находит сборка: каждый — пара `records/<Имя>.hpp` и `records/<Имя>.cpp` со `struct <Имя>` и `static describe()`. CMake-функция `platform_add_records` (`cmake/PlatformRecords.cmake`) находит файлы через `file(GLOB CONFIGURE_DEPENDS)`, добавляет их в цель и создаёт в каталоге сборки `<Модуль>Records.cpp` с `records()`: все Record по алфавиту. Это исключение из правила «без `file(GLOB)`», только для папок `records`. Нет `.hpp` к `.cpp` — ошибка CMake; нет `describe()` — ошибка сборки.
- **D-020.** Модуль заказчика добавляет поля и табличные части в Record других модулей: интерфейсу нужна точка для таких расширений.
- `Configuration` и `InfobaseManager` не меняются: меняется только то, как `installedModules()` их заполняет.

## Что сделать

### 1. Kernel: интерфейс модуля

`kernel/include/platform/kernel/Module.hpp`, `kernel/src/Module.cpp`:

```cpp
// Общая часть модуля (D-055): то, что нужно и клиенту, и серверу.
class Module {
public:
    virtual ~Module() = default;

    // Имя и зависимости.
    virtual ModuleDescriptor descriptor() const = 0;
    // Свои Record, по одному на файл.
    virtual std::vector<RecordDescriptor> records() const = 0;
    // Поля и табличные части в Record других модулей (D-020). По умолчанию их нет.
    virtual void extend(SchemaBuilder& /*builder*/) const {}
};

// Добавляет описание модуля, его Record, затем расширения.
void addModule(SchemaBuilder& builder, const Module& module);
// Схема из модулей в этом порядке: зависимости раньше зависящих.
Schema buildSchema(const std::vector<const Module*>& modules);
```

`Module.hpp` подключает `SchemaBuilder.hpp`.

### 2. Kernel: модуль platform

- `kernel/include/platform/kernel/PlatformUser.hpp`, `src/PlatformUser.cpp`: `struct PlatformUser` переезжает сюда и получает `static RecordDescriptor describe();` — описание из нынешнего `addPlatformModule`.
- `PlatformModule.hpp` подключает `Module.hpp` и `PlatformUser.hpp` (чтобы прежние `#include` продолжали работать), встроенные пользователи остаются в нём. Вместо `addPlatformModule` — `class PlatformModule final : public Module`: имя `platform` без зависимостей, Record — `PlatformUser::describe()`.
- Вызовы `addPlatformModule(builder)` в тестах заменить на `addModule(builder, PlatformModule())`.

### 3. Модуль trade

- `cmake/PlatformRecords.cmake`, подключён в корневом `CMakeLists.txt` после `PlatformSanitizers`: `platform_add_records(target MODULE_CLASS … MODULE_HEADER … NAMESPACE … SOURCE_DIR … INCLUDE_DIR … HEADER_DIR …)`. Для каждого `SOURCE_DIR/*.cpp` (по алфавиту) нужен `INCLUDE_DIR/HEADER_DIR/<Имя>.hpp`, иначе `FATAL_ERROR`; оба файла идут в `target_sources`. Созданный `/generated/<MODULE_CLASS>Records.cpp` подключает `MODULE_HEADER` и все заголовки Record и определяет `<MODULE_CLASS>::records() const`, возвращающий `{<Имя>::describe(), …}`. Писать через `file(CONFIGURE … )`: файл перезаписывается, только если изменился. Пустая папка — `FATAL_ERROR`.
- `shared/include/platform/trade/records/Unit.hpp`, `Product.hpp`, `Receipt.hpp` и `shared/src/records/Unit.cpp`, `Product.cpp`, `Receipt.cpp`. В `.hpp` — нынешняя структура и `static kernel::RecordDescriptor describe();`, в `.cpp` — описание из `addTradeModule`. Поля, типы, обязательность — без изменений. Имена полей и табличной части брать из ключей: `std::string(kTitle.name)`, `std::string(Line::kPartName)`, чтобы ключ и поле не разошлись.
- `TradeModule.hpp` — `kTradeModuleName` и `class TradeModule final : public kernel::Module`: модуль `trade`, зависит от `platform`, `records()` объявлен, но в `TradeModule.cpp` не определяется: его создаёт `platform_add_records(platform_trade MODULE_CLASS TradeModule MODULE_HEADER platform/trade/TradeModule.hpp NAMESPACE platform::trade SOURCE_DIR …/shared/src/records INCLUDE_DIR …/shared/include HEADER_DIR platform/trade/records)` в `modules/trade/CMakeLists.txt`. Порядок Record — по алфавиту: ссылки проверяет `build`, таблицы реорганизация создаёт в любом порядке. Заголовки Record в `TradeModule.hpp` не подключаются: кто пользуется `Unit`, подключает `platform/trade/records/Unit.hpp`. Комментарий над классом: новый Record — пара файлов в `records` со `struct <Имя>` и `describe()`, больше ничего; при переименовании — прежнее имя в `previousNames`.
- `addTradeModule` удалить.

### 4. Storage: серверная часть модуля

`storage/include/platform/storage/ServerModule.hpp`, только заголовок:

```cpp
// Серверная часть модуля (D-055): на клиент не попадает. На этапе 3 сюда добавятся события
// "перед записью" и "после записи".
class ServerModule {
public:
    virtual ~ServerModule() = default;

    // Общая часть.
    virtual const kernel::Module& shared() const = 0;
    // Версия и обработчики обновления (D-049). updates().module - имя этого модуля.
    virtual ModuleUpdates updates() const = 0;
    // Демо-данные для add-demo-data, schema - со всеми модулями. По умолчанию их нет.
    virtual std::vector<AuthoredCommit> demoData(const kernel::Schema& /*schema*/) const {
        return {};
    }
};
```

Серверная часть держит общую, а не наследует её: клиент получит только общую.

### 5. Trade: серверная часть

- `server/include/platform/trade/TradeServerModule.hpp` — `class TradeServerModule final : public storage::ServerModule`. `server/src/TradeServerModule.cpp` — `shared()` отдаёт `static const TradeModule`.
- `TradeUpdates.cpp` определяет `TradeServerModule::updates()` (сейчас `{"trade", 1, {}}`), `TradeDemoData.cpp` — `TradeServerModule::demoData(schema)` с нынешним содержимым `tradeDemoData`. Демо-данные не меняются.
- `TradeUpdates.hpp` и `TradeDemoData.hpp` удалить, в `CMakeLists.txt` — новые файлы вместо них.

### 6. Server

- `PlatformUpdates.hpp/.cpp`: `platformUpdates()` остаётся, рядом — `class PlatformServerModule final : public storage::ServerModule`, `shared()` — `static const kernel::PlatformModule`, `updates()` — `platformUpdates()`.
- `InstalledModules.cpp`: модули сборки — `static` объекты `PlatformServerModule` и `trade::TradeServerModule` в списке `std::vector<const storage::ServerModule*>`, зависимости раньше зависящих. `installedModules()` идёт по списку циклом:
  - схема — `kernel::buildSchema` из `shared()` всех модулей;
  - `modules` — `updates()` каждого; если `updates().module` не совпадает с именем модуля — `storage::StorageError` «Модуль trade: обновления другого модуля …»;
  - `demoData` — функция, которая по порядку склеивает `demoData(schema)` всех модулей.
  Имена `platform` и `trade` в `InstalledModules.cpp` больше нигде не встречаются, кроме списка модулей.

## Тесты

Новых тестов нет, их остаётся 178.

- `TradeModuleTest`: схема — `buildSchema({&platform, &trade})` из локальных `PlatformModule` и `TradeModule`; подключить `platform/trade/records/Unit.hpp`, `Product.hpp`, `Receipt.hpp`.
- `PlatformModuleTest`, `TestSchema.hpp`, `ReorganizationTest.cpp`, `InfobaseTest.hpp`: `addModule(builder, PlatformModule())`.
- `PlatformModuleTest.CustomerModuleExtendsUsers`: модуль заказчика `acme` — локальный класс `AcmeModule` без своих Record, его `extend()` добавляет `acme_phone` в пользователя; схема — `buildSchema({&platformModule, &acmeModule})`.
- `InstalledModulesTest` не меняется, в том числе `ReleasedFormatStays` и `DemoDataHasHistoryAndIsAddedOnce`.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`. Новые файлы — в `CMakeLists.txt`, удалённые — убрать оттуда; исключение — папки `records` (D-056).
- Без расширений компилятора и отключения предупреждений. Не вставляй в начало `std::vector` из структур с векторами через `insert`: GCC 13 даёт ложное `-Wnull-dereference`.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
./build/release/bin/platform_server update-infobase demo
./build/release/bin/platform_server add-demo-data demo
grep -rn 'addPlatformModule\|addTradeModule\|tradeDemoData' kernel storage modules server
```

- Сборка без предупреждений, все 178 тестов проходят, формат без замечаний.
- `update-infobase demo` печатает только `demo: готова`, без единого действия: таблицы не изменились.
- `add-demo-data demo` печатает «демо-данные уже есть».
- `grep` ничего не находит.

## Отчёт

1. **Файлы** — созданные, изменённые и удалённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
