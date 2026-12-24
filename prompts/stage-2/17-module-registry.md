# Этап 2 · Подзадача 17 — Модуль без правок платформы

## Цель

Новый модуль подключается без правки файлов платформы (фаза 1 D-058). Модуль в `modules/` или во внешнем каталоге сам регистрирует себя в CMake, сборка создаёт список модулей сервера, а порядок модулей по зависимостям сервер вычисляет сам. Точка входа модуля уже такая, какой она будет у загружаемой библиотеки (фаза 2, этап 6).

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux.
- Модуль (D-055, D-056): общая часть `kernel::Module` (`descriptor()` — имя и зависимости, `records()` создаёт `platform_add_records`), серверная `storage::ServerModule` (`shared()`, `updates()`, `demoData()`).
- Сейчас новый модуль правит три файла платформы: `modules/CMakeLists.txt` (`add_subdirectory`), `server/CMakeLists.txt` (линковка) и `server/src/InstalledModules.cpp` (экземпляр и место в списке «зависимости раньше зависящих»).
- `server/src/PlatformUpdates.hpp` — `PlatformServerModule`, служебный модуль `platform`, встроенный в сервер.
- `cmake/PlatformRecords.cmake` — образец функции, которая создаёт исходник через `file(CONFIGURE ... @ONLY)`.
- Тесты: `server/tests/InstalledModulesTest.cpp`. Сейчас тестов 180.

## Зависимости

Подзадача 2.15 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-058, фаза 1.** Модуль — каталог со своим `CMakeLists.txt`, который вызывает `platform_add_module`. Внешние каталоги — опция `PLATFORM_MODULE_DIRS`. Порядок модулей — по `ModuleDescriptor::dependencies`. Точка входа одна для обеих фаз: `extern "C"` функция отдаёт версию ABI, имя и `ServerModule`.
- Пока модули линкуются в сервер статически, у каждой точки входа своё имя `platform_module_entry_<имя>`; в фазе 2 поменяется только макрос.
- Подкаталоги `modules/` находит `file(GLOB)` — исключение из правила «без GLOB», как папки `records` (D-056).

## Что сделать

### 1. storage/ModuleEntry.hpp (в CMakeLists.txt)

- `kModuleAbiVersion = 1`, `struct ModuleEntry { int abiVersion; const char* name; const ServerModule* module; }`.
- Макрос `PLATFORM_SERVER_MODULE(name, type)`: объявляет и определяет `extern "C" const ModuleEntry* platform_module_entry_##name()` со статическими `type instance{}` и `ModuleEntry{kModuleAbiVersion, #name, &instance}`.

### 2. CMake

- `cmake/PlatformModules.cmake` (подключить в корне после `PlatformRecords`):
  - `platform_add_module(<имя> SERVER_TARGET <цель>)`: имя — до 16 строчных латинских букв и цифр, с буквы, не `platform`; цель должна существовать; повтор имени — `FATAL_ERROR`. Имя и цель — в глобальные свойства `PLATFORM_MODULE_NAMES`, `PLATFORM_MODULE_TARGETS`.
  - `platform_link_modules(<цель>)`: создаёт `generated/ModuleEntries.cpp` с объявлениями точек входа и `platform::server::moduleEntries()`, добавляет его в цель и линкует её со всеми целями модулей.
- `modules/CMakeLists.txt`: `add_subdirectory` для каждого подкаталога с `CMakeLists.txt`, по алфавиту, `GLOB ... CONFIGURE_DEPENDS`.
- Корень: кэш-переменная `PLATFORM_MODULE_DIRS` (через `;`); после `modules` — `add_subdirectory(<абсолютный путь> ${CMAKE_BINARY_DIR}/external/<имя каталога>)` для каждого, нет `CMakeLists.txt` — `FATAL_ERROR`.
- `modules/trade/CMakeLists.txt`: `platform_add_module(trade SERVER_TARGET platform_trade_server)`; в `TradeServerModule.cpp` — `PLATFORM_SERVER_MODULE(trade, platform::trade::TradeServerModule)`.
- `server/CMakeLists.txt`: без линковки с `trade`, `platform_link_modules(platform_server_core)`, в списке файлов `src/ModuleEntries.hpp`.

### 3. Server

- `ModuleEntries.hpp`: объявление `std::vector<const storage::ModuleEntry*> moduleEntries();`.
- `InstalledModules.hpp/.cpp`:
  - модули сервера — `PlatformServerModule` и все из `moduleEntries()`; другая `abiVersion` — `StorageError` «Модуль trade собран с версией ABI 2, а сервер - с 1: пересоберите модуль»;
  - `orderByDependencies(modules)`: сначала проверка, что все зависимости есть («Модуль acme зависит от модуля trade, которого нет на сервере»), затем раз за разом первый модуль, чьи зависимости уже поставлены; не нашёлся — «Модули зависят друг от друга по кругу: a, b»;
  - `descriptor()` возвращает значение: не держать ссылок на его поля.

## Тесты

- `InstalledModulesTest`, новый `OrdersModulesByDependencies` без базы: `FakeModule` (наследует `ServerModule` и `kernel::Module`, без Record); `acme(trade, platform)`, `trade(platform)`, `platform`, `reports(platform)` → `platform trade acme reports`; неизвестная зависимость и круг — `StorageError`.

Тестов станет 181.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`, макросы — `PLATFORM_`.
- Без расширений компилятора и отключения предупреждений.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
./build/release/bin/platform_server
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- `grep -rn 'platform/trade\|trade::' server/src server/CMakeLists.txt` ничего не находит: сервер о модуле trade не знает.
- Сервер, как и раньше, открывает базы с модулем `trade`.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
