# Этап 6 · Подзадача 5 — Модули на клиенте

## Цель

Клиент сам загружает общие части модулей из каталога рядом с программой: `.so` на Linux, `.dll` в Windows. При сборке он о модулях не знает. Проверка паспорта — та же, что на сервере.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер (Linux), клиент (Linux и Windows), PostgreSQL доступен только серверу. Корень репозитория — каталог `Platform`.
- Модуль — подкаталог `lib/modules/ИМЯ`: библиотека общей части, у сервера ещё и серверной, и паспорт `module.conf`. Паспорта читает и сверяет статическая библиотека `passport/` (`readCatalog`, `openLibrary`). До этой подзадачи каталогом пользуется только сервер, загрузка модулей — в `server/src/InstalledModules.cpp`.
- Клиент компонуется с общими частями: `platform_link_client_modules` в `cmake/PlatformModules.cmake` создаёт `clientModules()`, а в Windows копирует DLL модулей к программе.
- Какие модули нужны базе, сервер сообщает при подключении (6.4). Схему из них собирает функция `SchemaOf` (`client/include/platform/client/ConnectionTypes.hpp`).
- Программы лежат в `bin`, библиотеки в `lib`, в Windows `platform_kernel.dll` — в `bin`.

## Зависимости

6.4.

## Решения, под которые написана задача

- **D-099, D-118.** Клиент загружает только общие части. Ядро — одна разделяемая библиотека на процесс.
- **D-088.** Сначала сверяются паспорта, код модуля выполняется только после этого.
- **D-108.** Клиент собирается и без сервера.
- **D-116.** Модули базы называет сервер.
- **D-125.** Библиотека паспорта — отдельная, одна у сервера и клиента.
- **D-128.** Каталог всегда `../lib/modules` от программы. О негодном модуле клиент молчит, пока тот не понадобится базе.
- **D-098.** Одно правило — один тест.

## Что сделать

### Шаг 1. Общая загрузка в `passport/`

`passport/include/platform/passport/ModuleLoader.hpp`:

```cpp
struct ModuleReport { std::string name; std::string version; std::vector<std::string> problems; };

struct CatalogReport {
    std::filesystem::path folder;
    std::string error;                 // почему каталог не прочитан
    std::vector<ModuleReport> modules; // загруженные - в порядке зависимостей, потом остальные
    const ModuleReport* find(const std::string& name) const;
};

std::filesystem::path defaultModulesFolder();

using TakeModule = std::function<void(const CatalogModule& module, const kernel::Module& shared)>;
CatalogReport loadCatalog(const std::filesystem::path& folder, const Host& host, const TakeModule& take);
```

- `loadCatalog` читает каталог, для каждого годного модуля загружает общую часть, сверяет имя и зависимости из кода с паспортом и вызывает `take`. Исключение из `take` — модуль не подошёл, его текст — причина. Модуль, которому нужен незагруженный, не загружается.
- Путь к программе — в файлах `src/ProgramFileLinux.cpp` (`/proc/self/exe`) и `src/ProgramFileWindows.cpp` (`GetModuleFileNameW`, путь может быть длиннее `MAX_PATH`).

### Шаг 2. Сервер

`InstalledModules` переводится на `loadCatalog`: в `take` остаются загрузка серверной части и проверка, что схема собирается. Поля `folder`, `error`, `reports` заменяет `passport::CatalogReport catalog`. Вывод команд сервера не меняется.

### Шаг 3. Клиент

`client/include/platform/client/ClientModules.hpp` в `platform_client_core`:

- `loadClientModules(каталог)` — модуль `platform` и загруженные общие части; `Host` без `serverKey`;
- `schemaFrom(ClientModules)` — функция `SchemaOf`. Чего-то не хватает — `ServerError` с кодом `SchemaMismatch`: «Клиенту не хватает модулей этой базы: …. Нужен клиент из поставки этого сервера». О каждом модуле сказано, что его нет в каталоге (с путём) или почему он не загружен.

`ConsoleOptions::modules` заменить на `SchemaOf schemaOf`. `main.cpp` загружает модули из `defaultModulesFolder()`.

### Шаг 4. Сборка

- Удалить `platform_link_client_modules`, свойство `PLATFORM_CLIENT_MODULE_NAMES`, `client/src/ClientModules.hpp` и копирование DLL к программе.
- `platform_client` зависит от цели `platform_module_passports`: собрали клиент — каталог модулей готов.

## Тесты

- Новый `ClientModules.SchemaOfInfobaseOrReason` в `client/tests`, идёт на обеих ОС: схема — только из названных модулей; негодный модуль не мешает базе, которой он не нужен; в ошибке названы оба случая — модуля нет и библиотеку заменили.
- Тесты консоли на сервере берут модули через `loadClientModules(PLATFORM_TEST_MODULES)`.
- Других новых тестов не нужно: сверку паспортов и порядок загрузки проверяют `ModuleCatalogTest` и `InstalledModulesTest`.

## Ограничения

- Код для одной ОС — в отдельном файле с `${CMAKE_SYSTEM_NAME}` в имени, без `#ifdef`.
- Комментарии в коде — на русском, коротко, только где без них непонятно.
- `passport` не знает ни о серверных частях модулей, ни о клиенте.

## Не трогать

`docs/`, `prompts/`, `.vscode/`, `CLAUDE.md`, `modules/`, протокол.

## Критерии приёмки

1. Прежние сценарии консоли работают на Linux и в Windows.
2. Клиент без подкаталога модуля называет модуль и каталог и не подключается к базе, где модуль включён. К базе без него подключается.
3. Клиенту хватает общих библиотек: серверные `.so` из его каталога можно убрать.
4. Программа клиента не скомпонована с библиотеками модулей.
5. Тесты зелёные на обеих Ubuntu (`release`, `asan`, на 26.04 ещё `tsan`) и в Windows, предупреждений нет, формат чистый.

## Отчёт

`reports/stage-6/05-client-modules.md`: файлы, команды и вывод, отклонения от задания, проблемы и вопросы.
