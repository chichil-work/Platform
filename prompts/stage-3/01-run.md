# Этап 3 · Подзадача 1 — Сервер в работе

## Цель

Команда `platform_server run` проверяет информационные базы, открывает те, которым не нужно обновление, и работает до SIGINT или SIGTERM. Таблицы баз меняет только явная команда `update-infobase ИМЯ` или `update-infobase --all`. Второй `run` на том же списке баз не запускается. Пока сервер работает, таблицы открытых баз заблокированы для других процессов. Настройки берутся из файла. Новая база создаётся с языком сортировки ICU. Сети ещё нет: она появится в 3.2.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, PostgreSQL 16.
- `server/src/InfobaseManager.*` — список информационных баз в служебной базе (`catalog_infobase`), создание, реорганизация (`update`, `updateAll`), удалённое, перенос колонок, демо-данные. Приватный `updateTables` подключается к базе и реорганизует её в одной транзакции.
- `server/src/CommandLine.*` — `runCommand(arguments, manager, output, errors)`; пустой список аргументов реорганизует все базы и завершается. `server/src/main.cpp` берёт адрес PostgreSQL из переменной `PLATFORM_POSTGRES`.
- `storage/include/platform/storage/` — `DatabaseServer` (создание баз, `createDatabase(name, templateDatabase)`), `Connection`, `Transaction` (`lockDatabase()` — `pg_advisory_xact_lock(7305812946)`, ждёт). Весь SQL — только в `storage/src/postgres/` (D-059).
- Тесты сервера с PostgreSQL наследуют `server/tests/InfobaseTest.hpp`. Сейчас тестов 171.

## Зависимости

Этап 2 закрыт, план этапа 3 принят.

## Решения, под которые написана задача

- **D-061.** Всё, что относится к одной открытой базе (блокировка, пул), живёт в отдельном объекте базы.
- **D-062.** `run` работает до SIGINT/SIGTERM и держит блокировку каждой открытой базы. Команды, которые меняют таблицы, на занятой базе отказывают. Настройки — файл `key = value`, путь `--config`, по умолчанию `/etc/platform/server.conf`. Пароль PostgreSQL в файл не пишется. У каждой открытой базы свой пул.
- **D-072.** `run` таблиц не меняет: пробная реорганизация с откатом, открываются базы, где менять нечего, у остальных — что сделает обновление. Обновление — `update-infobase ИМЯ` или `--all`. `run` держит блокировку списка баз, второй — «Сервер уже запущен». Без команды — справка.
- **D-069.** `create-infobase --locale`, по умолчанию `ru-RU`, база с правилами ICU. Язык хранится в списке баз.

## Что сделать

### 1. storage

- `Transaction::tryLockTables()` — `pg_try_advisory_xact_lock(7305812948)`, не ждёт, `false` если занято. `Connection::tryLockTables()` — `pg_try_advisory_lock(7305812948)` до закрытия подключения. Константа `kTablesLockKey` в `PostgresTransaction.hpp`. С `lockDatabase` ключ не совпадает: иначе пул работающего сервера ждал бы сам себя.
- `DatabaseServer::createDatabase(name, templateDatabase = {}, locale = {})`. С языком: `CREATE DATABASE … ENCODING 'UTF8' LOCALE_PROVIDER icu ICU_LOCALE '<язык>' TEMPLATE template0`. Язык и шаблон вместе — `StorageError`. Язык: латинские буквы, цифры и `-`, до 35 символов, и в `pg_collation` есть `collprovider = 'i' AND collname = '<язык>-x-icu'`, иначе `StorageError` «Язык "…" не поддерживается: у PostgreSQL нет для него правил сортировки ICU». Проверять заранее: PostgreSQL 16 на неизвестный язык только предупреждает.

### 2. server/src/Settings.hpp/.cpp

- `Settings { postgres; poolSize = 4; path = kDefaultSettingsPath; loaded = false; }`, `SettingsError : std::runtime_error`.
- `takeSettingsFile(arguments)` убирает `--config ФАЙЛ` из начала аргументов, нет пути — ошибка.
- `parseSettings(istream, path)`: пустые строки и `#` пропускаются; ключи `postgres` и `pool_size` (1–100); строка без `=`, неизвестный и повторный ключ, неверное значение, `password=` в адресе — `SettingsError` «path:N: …».
- `loadSettings(file)`: файла по умолчанию нет — значения по умолчанию, `loaded = false`; файла из `--config` нет или он не читается — ошибка.

### 3. server/src/ConnectionPool.hpp/.cpp

Пул подключений одной базы: фабрика и размер. `acquire()` отдаёт свободное, открывает новое, пока открыто меньше `size`, иначе ждёт (`mutex` + `condition_variable`). `Lease` — RAII, только перемещение, возвращает подключение в деструкторе. Ошибка подключения освобождает место. Подключение открывается без мьютекса.

### 4. InfobaseManager

- `Infobase::locale`; в `catalog_infobase` колонка `locale` — **может быть пустой**: у баз, созданных раньше, её нет. `create(name, locale = kDefaultLocale)`.
- `InfobaseState::Busy` и `NeedsUpdate`. `updateTables(infobase, policy, opening)` возвращает статус и подключение: с `opening` сначала `Connection::tryLockTables()`, затем в транзакции `Transaction::tryLockTables()`; не взялась — `Busy`. С `opening`, если в отчёте реорганизации есть действия или потери, — `NeedsUpdate` без фиксации.
- `lockServer()`: `openCatalog()` и `tryLockTables()` на подключении к служебной базе; занято — `nullptr`.
- `OpenInfobase` (подключение с блокировкой и `ConnectionPool`), `OpenedInfobases { statuses; infobases; }`, `openAll(poolSize)`: проверяет все базы через `updateTables(…, true)`, готовые остаются открытыми. `server_` — `shared_ptr`: пулы открытых баз могут пережить менеджер.
- `purgeDeleted`, `moveColumn` с `Allow` и `addDemoData` в начале транзакции берут `tryLockTables`, иначе `StorageError` «Информационная база "…" занята работающим сервером (platform_server run). Остановите его и повторите команду».

### 5. Команды

- `RunEnvironment { settings; waitForStop; }` — пятый параметр `runCommand` со значением по умолчанию.
- Без аргументов — справка, базы не трогаются. `update-infobase --all` — `updateAll`, код 1, если не все базы готовы.
- `run`: строка версии, «Настройки: путь» или «Настройки: файла … нет, значения по умолчанию», `lockServer` (занято — в поток ошибок «Сервер уже запущен: …», код 1), `openAll`, состояния баз, при `NeedsUpdate` — «Обновить все закрытые базы: platform_server update-infobase --all», «Сервер работает, открыто баз: N. Остановить: Ctrl+C или SIGTERM» со сбросом вывода, `waitForStop()`, закрытие баз, «Сервер остановлен».
- Состояние `NeedsUpdate`: «ИМЯ: закрыта, нужно обновление», действия отчёта, изменяемые значения, «Сделайте резервную копию и обновите: platform_server update-infobase ИМЯ».
- Состояние `Busy`: «ИМЯ: занята работающим сервером (platform_server run), база не изменена».
- `create-infobase ИМЯ [--locale ЯЗЫК]`, вывод «… создана, язык ru-RU». `list-infobases`: «demo (ru-RU)» или «demo (язык не задан)». Справка — с `--config`, `run`, `--locale`.
- `main.cpp`: `takeSettingsFile`, `loadSettings`, адрес PostgreSQL из настроек, `PLATFORM_POSTGRES` больше не читается. `waitForStop` блокирует SIGINT и SIGTERM `pthread_sigmask` и ждёт `sigwait`.
- `server/CMakeLists.txt`: новые файлы, `find_package(Threads REQUIRED)`, `Threads::Threads`.

## Тесты

- `SettingsTest.ReadsFileAndNamesWrongLine` — разбор, ошибки с номером строки, `--config`, нет файла.
- `ConnectionPoolTest.ReusesConnectionsAndWaitsForFree` — без PostgreSQL, подключение-заглушка: больше `size` не открывает, третий ждёт и получает возвращённое.
- `CommandLineTest.RunHoldsInfobasesUntilStopped` — внутри `waitForStop`: `update-infobase` даёт код 1 и «занята», второй `run` — код 1 и «Сервер уже запущен»; после остановки `update-infobase` проходит.
- `RunWaitsForExplicitUpdate` (вместо `StartPrintsWhatChanged`): `run` с новой схемой — «закрыта, нужно обновление», колонки нет, открыто 0; `update-infobase --all` добавляет её; следующий `run` открывает базу.
- Тесты, которые запускали сервер без аргументов, вызывают `update-infobase --all` или `update-infobase ИМЯ`; `PrintsHelpWithoutDatabase` — справка и без аргументов.
- В `CreatesSeveralInfobasesWithTables` — язык по умолчанию и `en-US`, `pg_database.datlocprovider = 'i'`. В `RejectsWrongNamesAndForeignDatabase` — неизвестный и неверный язык, базы не остаётся. В `RejectsWrongCommands` — `run a`, `create-infobase a --locale`. `CommandsCreateAndListInfobases` — новый вывод списка.

Тестов станет 174.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- SQL — только в `storage/src/postgres/`.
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
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- `grep -rn 'pg_' server/src` ничего не находит.
- `platform_server run` на базе `demo` работает до Ctrl+C; в это время `platform_server update-infobase demo` в другом терминале отказывает, второй `run` сообщает «Сервер уже запущен»; после остановки `update-infobase demo` проходит.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
