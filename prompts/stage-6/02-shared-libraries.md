# Этап 6 · Подзадача 2 — Опыт: модуль в динамической библиотеке

## Цель

Проверить на деле, что модуль может жить в своей `.so` или `.dll`: `kernel` и `storage` становятся разделяемыми библиотеками, `trade` загружается по файлу во время работы, через границу проходят записи, исключения и память. Поведение программ не меняется.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер (Linux), клиент (Linux и Windows), PostgreSQL доступен только серверу. Корень репозитория — каталог `Platform`.
- `kernel` — типы данных и описания Record, нужен всем. `storage` — работа с PostgreSQL, только у сервера. Сейчас обе библиотеки статические.
- Модуль — подкаталог в `modules/` (отдельный репозиторий, сабмодуль). У него две части: общая (`platform_trade`, класс `kernel::Module`) — клиенту и серверу; серверная (`platform_trade_server`, класс `storage::ServerModule`) — только серверу. Модуль регистрируют функции из `cmake/PlatformModules.cmake`: `platform_add_module` и `platform_add_server_module`. По ним CMake создаёт `ModuleEntries.cpp` сервера и `ClientModules.cpp` клиента.
- У серверной части уже есть точка входа — макрос `PLATFORM_SERVER_MODULE` в `storage/include/platform/storage/ModuleEntry.hpp`. У общей части её нет: клиент создаёт объект класса модуля сам.
- Под Windows сервер не собирается (D-112), поэтому `storage` и серверные части там не проверяются.
- Под Windows библиотека C++ общая (`/MD`), остальные зависимости вкомпонованы (`x64-windows-static-md`).

## Зависимости

6.1.

## Решения, под которые написана задача

- **D-058.** Модуль — библиотека с точкой входа `extern "C"`, загруженная библиотека не выгружается до конца процесса.
- **D-118.** `kernel` и `storage` — разделяемые, остальное остаётся внутри программ. Экспорт — явным макросом. Способ экспорта подтверждает этот опыт.
- **D-124** (предложено). Макрос экспорта — только у `kernel` и `storage`. Из библиотеки модуля видна одна точка входа. На Linux всё непомеченное скрыто, как под Windows.
- **D-110.** Код для ОС — в файлах `…Linux.cpp` и `…Windows.cpp`, `#ifdef` по ОС в исходниках нет.
- **D-098.** Одно правило — один тест.

## Что сделать

### Шаг 1. Функции CMake

Новый `cmake/PlatformLibraries.cmake`, подключить в корневом `CMakeLists.txt` перед `PlatformRecords`:

- `platform_hide_symbols(target)` — `CXX_VISIBILITY_PRESET hidden`, `VISIBILITY_INLINES_HIDDEN ON`; для `SHARED` не под Windows ещё `LINKER:-z,defs`: чего не хватает библиотеке, видно при её сборке.
- `platform_export_header(target name [MODULE_EXPORT])` — создаёт `<platform/name/Export.hpp>` с макросом `PLATFORM_<NAME>_EXPORT`: `__declspec(dllexport)` при сборке самой библиотеки (признак `PLATFORM_<NAME>_BUILDING` у цели) и `dllimport` у остальных, на Linux — `visibility("default")`. С `MODULE_EXPORT` — ещё `PLATFORM_MODULE_EXPORT`, который всегда отдаёт. Не `GenerateExportHeader`: его заголовок зависит от версии CMake, а в 6.3 хеш открытых заголовков войдёт в ключ сборки.

В корневом `CMakeLists.txt` — `CMAKE_BUILD_RPATH_USE_ORIGIN ON`: программы ищут библиотеки в `../lib` от себя, каталоги `bin` и `lib` вместе можно перенести.

### Шаг 2. kernel и storage

- `platform_kernel` — `SHARED`, заголовок экспорта с `MODULE_EXPORT`. Для MSVC — `PUBLIC /wd4251 /wd4275`: предупреждения о полях и базах из `std`, у платформы и модулей библиотека C++ одна.
- `platform_storage_objects` — `OBJECT` со всеми исходниками, `platform_storage` — `SHARED` из него. Тесты хранилища компонуются с `platform_storage_objects`: они проверяют и внутренние классы (`PostgresDialect`), а из библиотеки их не видно.
- Макрос экспорта в открытых заголовках:
  - класс с функциями в `.cpp`, интерфейс с виртуальными функциями, исключение — у всего класса: `class PLATFORM_KERNEL_EXPORT Record`;
  - свободная функция — перед типом результата;
  - простая `struct` с одной-двумя функциями в `.cpp` (`RecordDescriptor`, `PlatformUser`, `std::hash<Uuid>`) — только у этих функций;
  - `friend`-операторы `Decimal` — у каждого: макрос класса на них не действует;
  - шаблоны, `inline` и `constexpr` — ничего.

### Шаг 3. Загрузка библиотеки

`kernel/include/platform/kernel/DynamicLibrary.hpp`, `src/DynamicLibraryLinux.cpp`, `src/DynamicLibraryWindows.cpp` (в CMake — `src/DynamicLibrary${CMAKE_SYSTEM_NAME}.cpp`):

- конструктор загружает файл: `dlopen(полный путь, RTLD_NOW | RTLD_LOCAL)` или `LoadLibraryExW` с `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS`; неудача — `KernelError` с путём и причиной ОС. Под Windows на время загрузки включить `SEM_FAILCRITICALERRORS`, иначе на испорченный файл система открывает окно;
- `function<Вид>(имя)` — адрес функции или `KernelError`;
- библиотека не выгружается никогда, деструктора нет.

### Шаг 4. Модули

- `kernel/include/platform/kernel/ModuleEntry.hpp` — макрос `PLATFORM_SHARED_MODULE(name, type)`: функция `extern "C"` `platform_shared_module_<name>()`, возвращает `const kernel::Module*` на объект `static`.
- `PLATFORM_SERVER_MODULE` — добавить `PLATFORM_MODULE_EXPORT`. Имя функции и `kModuleAbiVersion` не менять: это 6.3.
- `platform_add_module(trade SHARED_TARGET platform_trade)`: `SHARED_CLASS` и `SHARED_HEADER` убрать, `ClientModules.cpp` вызывает точки входа. Обе функции проверяют, что цель — `SHARED`, и скрывают её символы.
- `platform_trade` и `platform_trade_server` — `SHARED`. `TradeServerModule::shared()` получает общую часть через `platform_shared_module_trade()`.

Программы по-прежнему компонуются с модулями: загружать их по файлу сервер начнёт в 6.3, клиент — в 6.5.

## Тесты

В `cmake/PlatformTesting.cmake` — `platform_test_loads(test library macro)`: зависимость и путь к библиотеке в макросе; с тестом библиотека не компонуется.

1. `kernel/tests/sample/` — маленький модуль для тестов платформы, `kernel/tests/DynamicLibraryTest.cpp`:
   - `ModuleSharesKernelWithProgram`: записи создают, меняют и удаляют по разные стороны; `VersionConflict` доходит со своими данными, исключение модуля ловится по `std::runtime_error`; `Uuid::generateV7` программы и модуля идут по возрастанию — `kernel` в процессе один;
   - `ReportsWhyLibraryIsNotUsable`: нет функции, нет файла, файл — не библиотека.
2. `modules/trade/tests/TradeModuleTest.cpp` — тот же тест, но модуль загружен по файлу.
3. `modules/trade/tests/TradeServerModuleTest.cpp` (только с сервером) — серверная часть загружена по файлу: имя, обновления, демо-данные; `KernelError` проходит через код модуля.

## Ограничения

- Предупреждений нет, формат — clang-format 18.
- Не делать паспорт, ключ сборки, поиск модулей в каталоге: это 6.3.
- git не запускать, коммиты — за владельцем. Их два: сначала в `modules/`, потом в платформе.

## Не трогать

Поведение и вывод программ, `protocol`, остальные тесты. Исполнитель не меняет `docs/`, `prompts/`, `.vscode/`, `CLAUDE.md`.

## Критерии приёмки

- [ ] Ubuntu 26.04 (GCC 15) и 24.04 (GCC 13): `release` и `asan` — 107 тестов, на 26.04 `tsan` — 36. Предупреждений нет.
- [ ] Windows, все три пресета: 48 тестов.
- [ ] `nm -DC --defined-only build/release/lib/libplatform_trade.so` показывает точку входа и не показывает `TradeModule`.
- [ ] Внешний модуль, собранный по разделу «Новый модуль» руководства через `PLATFORM_MODULE_DIRS`, работает на настоящем сервере под `asan`: добавляет поле в чужой Record, его обработчик получает транзакцию, ошибка СУБД проходит через модуль и отменяет обновление.
- [ ] Скопированные вместе `bin` и `lib` работают с другого места, под Windows — `platform_client.exe` с `platform_*.dll` рядом.
- [ ] `clang-format-18 --dry-run --Werror` ничего не выводит.

## Отчёт

`reports/stage-6/02-shared-libraries.md`: файлы, команды и вывод, отклонения от задания, проблемы и вопросы. Отдельно — что опыт меняет в 6.3 и дальше. Если сборка и тесты не запускались, так и написать.
