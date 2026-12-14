# Этап 0 · Подзадача 02 — Тестовая инфраструктура (GoogleTest + CTest)

## Цель

Подключить GoogleTest и CTest так, чтобы любой модуль добавлял тесты одной функцией, и написать первый тест для `platform::core::version()`.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20. Корень — каталог `Platform` (текущий рабочий каталог). Сборка идёт на Linux.
- После подзадачи 01 в проекте есть: корневой `CMakeLists.txt`, `CMakePresets.json` (пресеты `debug` и `release`), библиотека `platform_core` (алиас `platform::core`) с функцией `std::string_view platform::core::version() noexcept`, исполняемые файлы `platform_server` и `platform_client`.
- Тесты каждого модуля лежат рядом с модулем: `core/tests/`, позже `server/tests/` и т.д.

## Зависимости

Подзадача 01 выполнена, критерии её приёмки проходят. Если нет — остановись и напиши об этом в отчёте.

## Решения, под которые написана задача

- GoogleTest + CTest (зависит от D-010).
- Зависимости подключаются только через `find_package`; `FetchContent` — лишь как запасной вариант для GoogleTest (зависит от D-009).

## Что сделать

### `cmake/PlatformTesting.cmake` (новый файл)

1. Найти GoogleTest: `find_package(GTest 1.11 CONFIG QUIET)`.
2. Если не найден и опция `PLATFORM_FETCH_DEPENDENCIES` включена — скачать через `FetchContent`:
   репозиторий `https://github.com/google/googletest.git`, `GIT_TAG v1.15.2`, `GIT_SHALLOW TRUE`.
   Перед `FetchContent_MakeAvailable` выставить `INSTALL_GTEST OFF` и `BUILD_GMOCK ON`.
   Сразу после `FetchContent_MakeAvailable` пометь заголовки GoogleTest как системные, чтобы строгие
   предупреждения из следующей подзадачи не срабатывали внутри них: для каждой из целей `gtest`,
   `gtest_main`, `gmock`, `gmock_main` скопируй свойство `INTERFACE_INCLUDE_DIRECTORIES`
   в `INTERFACE_SYSTEM_INCLUDE_DIRECTORIES` (через `get_target_property` / `set_target_properties`).
   Если цели `GTest::gtest_main` и `GTest::gmock` после скачивания не существуют — создай их как `ALIAS`
   на `gtest_main` и `gmock`.
3. Если не найден и скачивание выключено — `FATAL_ERROR` с текстом, какие пакеты поставить
   (для Debian/Ubuntu — `libgtest-dev libgmock-dev`).
4. В обоих случаях должны быть доступны цели `GTest::gtest_main` и `GTest::gmock`. Если системный
   GoogleTest найден, но цели `GTest::gmock` в нём нет — это та же ситуация, что «не найден»:
   переходи к пункту 2 или 3.
5. `include(GoogleTest)`.
6. Функция `platform_add_test`:

   ```cmake
   platform_add_test(
       NAME   <имя исполняемого файла теста>
       SOURCES <файлы...>
       LIBS   <цели для линковки...>
   )
   ```

   Создаёт исполняемый файл, линкует его с `LIBS` и `GTest::gtest_main`, регистрирует тесты через
   `gtest_discover_tests(<NAME> DISCOVERY_MODE PRE_TEST)`. Разбор аргументов — через `cmake_parse_arguments`.
   Если `NAME` или `SOURCES` не переданы — `FATAL_ERROR`.

### Корневой `CMakeLists.txt`

- Опция `PLATFORM_BUILD_TESTS` (по умолчанию `ON`).
- Опция `PLATFORM_FETCH_DEPENDENCIES` (по умолчанию `ON`).
- Добавить `${CMAKE_SOURCE_DIR}/cmake` в `CMAKE_MODULE_PATH`.
- Если `PLATFORM_BUILD_TESTS` включена: `enable_testing()` и `include(PlatformTesting)` — до `add_subdirectory` модулей.

### `core/tests/` (новые файлы)

- `core/tests/CMakeLists.txt`: вызывает `platform_add_test(NAME platform_core_tests SOURCES VersionTest.cpp LIBS platform::core)`.
- `core/tests/VersionTest.cpp`, два теста в наборе `Version`:
  - `NotEmpty` — `version()` не пустая;
  - `MatchesProjectVersion` — `version()` равна `PLATFORM_EXPECTED_VERSION`. Это определение передай в тест из CMake через `target_compile_definitions(platform_core_tests PRIVATE PLATFORM_EXPECTED_VERSION="${PROJECT_VERSION}")`.
- В `core/CMakeLists.txt` добавить `add_subdirectory(tests)`, только если `PLATFORM_BUILD_TESTS` включена.

### `CMakePresets.json`

- Добавить test-пресеты `debug` и `release` (ссылаются на одноимённые configure-пресеты) с `"output": {"outputOnFailure": true}`.
- Остальные пресеты не менять.

### `README.md`

Добавить раздел про запуск тестов (`ctest --preset debug`) и про опции `PLATFORM_BUILD_TESTS` и `PLATFORM_FETCH_DEPENDENCIES`.

## Ограничения

- C++20, исходники в UTF-8, LF, отступ 4 пробела.
- Классы — `PascalCase`, функции и переменные — `camelCase`, пространства имён — `lower_case`.
- Никаких `include_directories` и `file(GLOB ...)`.
- GoogleTest не должен попадать в зависимости `platform_core`, `platform_server`, `platform_client`.
- Не устанавливай системные пакеты сам. Если чего-то не хватает, напиши в отчёте, что именно и какой командой это поставить.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, файлы `server/` и `client/`, а также всё за пределами каталога `Platform`.

## Критерии приёмки

Из каталога `Platform`:

```bash
rm -rf build
cmake --preset debug
cmake --build --preset debug
ctest --preset debug          # 100% tests passed, 2 теста: Version.NotEmpty и Version.MatchesProjectVersion
cmake --preset release
cmake --build --preset release
ctest --preset release
cmake --preset debug -DPLATFORM_BUILD_TESTS=OFF && cmake --build --preset debug   # собирается без GoogleTest
```

- Проверка, что тест ловит ошибку: временно поменяй ожидаемое значение в `MatchesProjectVersion`, убедись, что `ctest` падает, и верни как было. Покажи в отчёте вывод упавшего запуска.
- В отчёте укажи, откуда взялся GoogleTest: системный пакет или `FetchContent`.

## Отчёт

Ответь строго в таком формате:

1. **Созданные и изменённые файлы** — список путей.
2. **Команды и вывод** — каждая команда из критериев приёмки и её вывод (длинный вывод сборки можно сократить до последних строк).
3. **Откуда GoogleTest** — системный пакет (какая версия) или `FetchContent`.
4. **Отклонения от задания** — что и почему сделано иначе. Если отклонений нет, так и напиши.
5. **Проблемы и вопросы** — что не получилось или осталось неясным.
