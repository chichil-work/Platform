# Этап 5 · Подзадача 1 — Сборка клиента без сервера

## Цель

Клиент собирается без сервера, PostgreSQL и libpqxx. Обычная сборка на Linux остаётся прежней. Это нужно для клиента под Windows: сервер под Windows — отдельный будущий этап, до него там собирается только клиент.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux: Ubuntu 24.04 (GCC 13) и 26.04 (GCC 15).
- Корневой `CMakeLists.txt` всегда подключает `cmake/PlatformPqxx.cmake` (ищет libpqxx через pkg-config) и добавляет `kernel`, `protocol`, `storage`, `modules`, каталоги из `PLATFORM_MODULE_DIRS`, `server`, `client`.
- Клиенту нужны `kernel`, `protocol`, `client` и общие части модулей. Код клиента от `storage` и `server` не зависит.
- `cmake/PlatformModules.cmake`:
  - `platform_add_module(имя SERVER_TARGET … SHARED_TARGET … SHARED_CLASS … SHARED_HEADER …)` регистрирует обе части модуля, все четыре параметра обязательны;
  - `platform_link_modules` компонует сервер с серверными частями и создаёт `ModuleEntries.cpp`;
  - `platform_link_client_modules` компонует клиента с общими частями и создаёт `ClientModules.cpp`.
- `modules/trade/CMakeLists.txt` — единственный модуль: `platform_trade` (общая часть) и `platform_trade_server` (серверная, зависит от `platform::storage`).
- Тесты клиента лежат в `server/tests` и собираются вместе с сервером. Их перенос — подзадача 5.5, здесь их не трогать.

## Зависимости

Этап 4 завершён.

## Решения, под которые написана задача

- **D-108.** Опция `PLATFORM_BUILD_SERVER`: на Linux включена, на Windows выключена, и включить её там пока нельзя. Серверную часть модуль регистрирует отдельным вызовом `platform_add_server_module`.
- **D-058, D-086.** Новый модуль не меняет файлы платформы; клиент получает только общие части модулей.
- **D-099, D-112.** Клиент один на обе ОС. Сервер пока работает только на Linux, под Windows его сделают отдельным этапом: запрет в CMake — временный, в одном месте.

## Что сделать

### Шаг 1. Опция — `CMakeLists.txt`

1. Рядом с остальными опциями, после `project()`:

   ```cmake
   # Без сервера не нужны PostgreSQL и libpqxx (D-108). Под Windows сервера пока нет (D-112).
   if(WIN32)
       set(serverByDefault OFF)
   else()
       set(serverByDefault ON)
   endif()
   option(PLATFORM_BUILD_SERVER "Собирать сервер и хранилище" ${serverByDefault})
   if(WIN32 AND PLATFORM_BUILD_SERVER)
       message(FATAL_ERROR "Сервер под Windows пока не собирается: уберите PLATFORM_BUILD_SERVER")
   endif()
   ```

2. `include(PlatformPqxx)`, `add_subdirectory(storage)` и `add_subdirectory(server)` — только если `PLATFORM_BUILD_SERVER` включена. Порядок подкаталогов не менять.
3. Protobuf, OpenSSL, Boost и Threads ищутся всегда: они нужны клиенту.

### Шаг 2. Регистрация модуля — `cmake/PlatformModules.cmake`

1. Из `platform_add_module` убрать `SERVER_TARGET`. Остальные три параметра обязательны, проверки имени, цели и повтора прежние. Неизвестный параметр — ошибка с его именем: модуль, написанный по-старому, должен получить понятный отказ, а не остаться без серверной части.
2. Новая функция `platform_add_server_module(<имя> <цель>)`. Ошибка `FATAL_ERROR` с именем модуля, если:
   - модуль ещё не добавлен через `platform_add_module`;
   - такой цели нет;
   - серверная часть у модуля уже есть.

   Цель хранить в свойстве `PLATFORM_MODULE_<имя>_SERVER_TARGET`, общий список `PLATFORM_MODULE_TARGETS` убрать.
3. `platform_link_modules` обходит модули в порядке `platform_add_module`, как сейчас. У модуля нет серверной части — `FATAL_ERROR` с его именем и подсказкой вызвать `platform_add_server_module`.
4. `platform_link_client_modules` не меняется.
5. Обновить комментарий в начале файла: пример с двумя вызовами.

Содержимое созданных `ModuleEntries.cpp` и `ClientModules.cpp` не меняется.

### Шаг 3. Модуль — `modules/trade/CMakeLists.txt`

После общей части:

```cmake
platform_add_module(trade
    SHARED_TARGET platform_trade
    SHARED_CLASS platform::trade::TradeModule
    SHARED_HEADER platform/trade/TradeModule.hpp)
```

Цель `platform_trade_server` со всеми её настройками и вызов `platform_add_server_module(trade platform_trade_server)` — внутри `if(PLATFORM_BUILD_SERVER)`.

### Шаг 4. Комментарии и README

- Комментарии, где упомянуто, что `platform_add_module` регистрирует серверную часть, исправить: `storage/include/platform/storage/ModuleEntry.hpp`, `server/src/ModuleEntries.hpp`, `server/CMakeLists.txt`. Найти остальные: `grep -rn "platform_add_module" --include='*.hpp' --include='*.cpp' --include='CMakeLists.txt' --include='*.cmake' .`
- `README.md`, таблица «Опции CMake»: строка `PLATFORM_BUILD_SERVER`, по умолчанию `ON` на Linux, «Собирать сервер. `OFF` — только клиент, без PostgreSQL и libpqxx; на Windows пока только `OFF`».

## Тесты

Новых тестов нет: рабочий код не меняется, правило проверяет сама сборка. Число тестов обычной сборки — 145, сборки без сервера — 69 (`kernel` 63, `protocol` 5, `modules/trade` 1).

## Ограничения

- CMake ≥ 3.22, сообщения и комментарии на русском, коротко, в стиле соседних файлов.
- Код C++ не меняется, кроме комментариев из шага 4.
- Пресеты для Windows, vcpkg, флаги MSVC не добавлять: это 5.2.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте, а не решать самому.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `.github/`, `CMakePresets.json`, все тесты. Инструкцию о новом модуле в `docs/guide.html` обновит архитектор.

## Критерии приёмки

Сборка без сервера. `CMAKE_DISABLE_FIND_PACKAGE_PkgConfig` запрещает искать pkg-config: если сборка всё ещё обращается к libpqxx, первая команда завершится ошибкой, даже когда библиотека установлена.

```bash
cmake --preset release -B build/client-only -DPLATFORM_BUILD_SERVER=OFF -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON -DPLATFORM_WARNINGS_AS_ERRORS=ON
cmake --build build/client-only -j4
ctest --test-dir build/client-only --output-on-failure --no-tests=error
ls build/client-only/bin
./build/client-only/bin/platform_client
```

- 69 тестов, все проходят.
- В `bin` есть `platform_client` и нет `platform_server`.
- `platform_client` без аргументов печатает версию и подсказку.

Обычная сборка:

```bash
cmake --preset release -DPLATFORM_WARNINGS_AS_ERRORS=ON && cmake --build --preset release && ctest --preset release
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
```

- 145 тестов, все проходят, `Skipped` нет (нужна переменная `PLATFORM_TEST_POSTGRES`).

Понятные отказы — проверить по одному, временно испортив `modules/trade/CMakeLists.txt`, и вернуть файл:

- вызов `platform_add_server_module` убран — ошибка называет модуль `trade` и нужную функцию;
- в `platform_add_module` оставлен `SERVER_TARGET` — ошибка называет этот параметр.

## Отчёт

Сохранить в `reports/stage-5/01-client-only-build.md`:

1. **Файлы** — изменённые.
2. **Команды и вывод** — последние строки каждой команды приёмки и тексты обоих отказов. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — сколько в обычной сборке и сколько без сервера.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
