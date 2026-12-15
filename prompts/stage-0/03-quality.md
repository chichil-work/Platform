# Этап 0 · Подзадача 03 — Предупреждения, санитайзеры и стиль кода

## Цель

Сделать так, чтобы весь код проекта собирался со строгими предупреждениями, проверялся санитайзерами и форматировался единообразно.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20. Корень — каталог `Platform` (текущий рабочий каталог). Сборка идёт на Linux; позже добавится Windows (MSVC).
- После подзадач 01 и 02 в проекте есть: корневой `CMakeLists.txt`, `CMakePresets.json` (configure/build/test-пресеты `debug` и `release`), `cmake/PlatformTesting.cmake` с функцией `platform_add_test`, цели `platform_core`, `platform_server`, `platform_client`, `platform_core_tests`.

## Зависимости

Подзадачи 01 и 02 выполнены, их критерии приёмки проходят. Если нет — остановись и напиши об этом в отчёте.

## Решения, под которые написана задача

- Соглашения об именах и стиле (зависит от D-011).

## Что сделать

### `cmake/PlatformWarnings.cmake` (новый файл)

- Опция `PLATFORM_WARNINGS_AS_ERRORS` (по умолчанию `OFF`).
- Функция `platform_set_warnings(<target>)`, добавляет флаги через `target_compile_options(<target> PRIVATE ...)`:
  - GCC и Clang: `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Wnon-virtual-dtor -Wold-style-cast -Woverloaded-virtual -Wcast-align -Wnull-dereference`; при `PLATFORM_WARNINGS_AS_ERRORS` — ещё `-Werror`.
  - MSVC: `/W4 /permissive-`; при `PLATFORM_WARNINGS_AS_ERRORS` — ещё `/WX`.
- Применить ко всем нашим целям: `platform_core`, `platform_server`, `platform_client`. Для тестов — внутри `platform_add_test`.
- **Не применять** к сторонним целям (GoogleTest). Глобальные `add_compile_options` и `CMAKE_CXX_FLAGS` не использовать.

### `cmake/PlatformSanitizers.cmake` (новый файл)

- Опция `PLATFORM_ENABLE_SANITIZERS` (по умолчанию `OFF`).
- Функция `platform_enable_sanitizers(<target>)`: для GCC и Clang добавляет `-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all` и в compile, и в link options. Для MSVC — ничего не делает, но пишет `message(WARNING ...)` один раз.
- Применить к тем же целям, что и предупреждения, включая тесты.

### Корневой `CMakeLists.txt`

Подключить оба модуля через `include(...)` до `add_subdirectory` модулей.

### `CMakePresets.json`

- Configure-пресет `asan`: наследует `base`, `CMAKE_BUILD_TYPE=Debug`, `PLATFORM_ENABLE_SANITIZERS=ON`, `PLATFORM_WARNINGS_AS_ERRORS=ON`.
- Build- и test-пресеты `asan` (test-пресет с `outputOnFailure`).
- Остальные пресеты не менять.

### Файлы стиля в корне `Platform`

- `.clang-format`:
  ```yaml
  BasedOnStyle: LLVM
  IndentWidth: 4
  ColumnLimit: 100
  AccessModifierOffset: -4
  PointerAlignment: Left
  BreakBeforeBraces: Attach
  AllowShortFunctionsOnASingleLine: Inline
  NamespaceIndentation: None
  IncludeBlocks: Regroup
  SortIncludes: CaseSensitive
  ```
- `.clang-tidy`: включить `bugprone-*`, `performance-*`, `modernize-*`, `readability-identifier-naming`; выключить `modernize-use-trailing-return-type`. Настроить `readability-identifier-naming`:
  - классы, структуры, перечисления — `CamelCase`;
  - функции и методы — `camelBack`;
  - переменные и параметры — `camelBack`;
  - приватные и защищённые поля — `camelBack` с суффиксом `_`;
  - `constexpr`-переменные и глобальные константы — `CamelCase` с префиксом `k`;
  - пространства имён — `lower_case`.

  `HeaderFilterRegex` — только заголовки проекта (`core/|server/|client/`).
- `.editorconfig`: `charset = utf-8`, `end_of_line = lf`, `insert_final_newline = true`, `indent_style = space`, `indent_size = 4`; для `*.json`, `*.yml`, `*.yaml` — `indent_size = 2`.
- `.gitignore` уже существует: не перезаписывай его и не удаляй строки, только допиши недостающие из списка `build/`, `.cache/`, `CMakeUserPresets.json`, `compile_commands.json`.

### Код

- Отформатировать все существующие `.cpp` и `.hpp` проекта через `clang-format -i`.
- Исправить код так, чтобы сборка в пресете `asan` проходила без предупреждений.

### `README.md`

Добавить раздел: пресет `asan`, опции `PLATFORM_WARNINGS_AS_ERRORS` и `PLATFORM_ENABLE_SANITIZERS`, команды форматирования и проверки стиля.

## Ограничения

- Не отключать предупреждения ради прохождения сборки (`#pragma`, `-Wno-...`) — исправлять код. Это правило
  про наш код. Заголовки сторонних библиотек (GoogleTest) должны подключаться как системные
  (подзадача 02 уже должна это делать). Если предупреждения всё же идут из сторонних заголовков —
  не правь их и не отключай предупреждения, а опиши ситуацию в отчёте с выводом компилятора.
- Исходники в UTF-8, LF.
- Не устанавливай системные пакеты сам. Если нет `clang-format` или `clang-tidy`, напиши в отчёте, как их поставить, и выполни остальное.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, а также всё за пределами каталога `Platform`.

## Критерии приёмки

Из каталога `Platform`:

```bash
rm -rf build
cmake --preset asan && cmake --build --preset asan && ctest --preset asan    # 100% tests passed
./build/asan/bin/platform_server && ./build/asan/bin/platform_client         # без сообщений санитайзера
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
find core server client -name '*.cpp' -o -name '*.hpp' | xargs clang-format --dry-run --Werror   # код 0, без вывода
```

- Проверка, что `-Werror` работает: временно добавь в `server/src/main.cpp` неиспользуемую переменную, убедись, что сборка в `asan` падает, и верни как было. Покажи в отчёте вывод ошибки.
- Проверка, что флаги не утекли в GoogleTest: покажи из `build/asan/compile_commands.json` команду компиляции одного файла GoogleTest (если он собирался через `FetchContent`) — в ней не должно быть `-Werror`.
- Если `clang-tidy` установлен: `clang-tidy -p build/debug core/src/Version.cpp server/src/main.cpp client/src/main.cpp` — приложи вывод. Это информационная проверка, не блокирующая.

## Отчёт

Ответь строго в таком формате:

1. **Созданные и изменённые файлы** — список путей.
2. **Команды и вывод** — каждая команда из критериев приёмки и её вывод (длинный вывод можно сократить до последних строк).
3. **Что пришлось исправить в коде** — какие предупреждения были и как исправлены.
4. **Отклонения от задания** — что и почему сделано иначе. Если отклонений нет, так и напиши.
5. **Проблемы и вопросы** — что не получилось или осталось неясным.
