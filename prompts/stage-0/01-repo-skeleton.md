# Этап 0 · Подзадача 01 — Каркас монорепозитория и корневой CMake

## Цель

Создать пустой, но собираемый каркас проекта: корневой CMake с пресетами, библиотеку `core` и два исполняемых файла — `platform_server` и `platform_client`, которые печатают версию.

## Контекст

- Проект — платформа автоматизации бизнес-процессов: сервер приложений на C++, толстый нативный клиент на C++, PostgreSQL доступен только серверу.
- `core` — общая библиотека, которая позже будет линковаться и в клиент, и в сервер. **В ней никогда не должно быть зависимостей от БД, сети или UI.**
- Корень проекта — каталог `Platform` (текущий рабочий каталог). Сборка идёт на Linux.
- Сейчас в `Platform` уже есть: `CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`. Остальное создаёшь ты.
- В `.vscode/` уже настроены задачи и отладка под пресеты `debug`, `release`, `asan` и пути `build/<пресет>/bin/<имя>`. Поэтому имена пресетов, целей и каталог `bin` должны быть ровно такими, как в задании.

## Зависимости

Нет. Это первая подзадача.

## Решения, под которые написана задача

- C++20, CMake ≥ 3.22 с `CMakePresets.json` (зависит от D-008).
- Структура каталогов и имена (зависит от D-011).

## Что сделать

Создай ровно такую структуру:

```
Platform/
├── CMakeLists.txt
├── CMakePresets.json
├── README.md
├── core/
│   ├── CMakeLists.txt
│   ├── include/platform/core/Version.hpp
│   └── src/Version.cpp
├── server/
│   ├── CMakeLists.txt
│   └── src/main.cpp
└── client/
    ├── CMakeLists.txt
    └── src/main.cpp
```

### `CMakeLists.txt` (корень)

- `cmake_minimum_required(VERSION 3.22)`
- `project(Platform VERSION 0.0.1 LANGUAGES CXX)`
- `CMAKE_CXX_STANDARD 20`, `CMAKE_CXX_STANDARD_REQUIRED ON`, `CMAKE_CXX_EXTENSIONS OFF`.
- Если `CMAKE_BUILD_TYPE` не задан и генератор не мультиконфигурационный — по умолчанию `Debug`.
- Исполняемые файлы складывать в `${CMAKE_BINARY_DIR}/bin`, библиотеки — в `${CMAKE_BINARY_DIR}/lib`.
- Запретить сборку в каталоге исходников (in-source build): если `CMAKE_SOURCE_DIR` равен `CMAKE_BINARY_DIR`, выдавать `FATAL_ERROR` с понятным текстом.
- `add_subdirectory(core)`, `add_subdirectory(server)`, `add_subdirectory(client)`.
- Никаких `find_package` на этой подзадаче.
- Никаких `include_directories` и `file(GLOB ...)`: только `target_*` команды и явные списки файлов.

### `core`

- Статическая библиотека `platform_core` и алиас `platform::core`.
- Публичный каталог заголовков: `core/include` (подключение — `#include <platform/core/Version.hpp>`).
- `Version.hpp`: в пространстве имён `platform::core` объявить `std::string_view version() noexcept;`.
- `Version.cpp`: возвращает версию проекта. Версию передать из CMake приватным определением `PLATFORM_VERSION="${PROJECT_VERSION}"` через `target_compile_definitions(... PRIVATE ...)`. Не хардкодить `"0.0.1"` в C++.

### `server` и `client`

- Исполняемые файлы `platform_server` и `platform_client`, каждый линкуется с `platform::core`.
- `main.cpp` печатает одну строку и завершается с кодом 0:
  - сервер: `Platform server 0.0.1`
  - клиент: `Platform client 0.0.1`

  Версию брать из `platform::core::version()`.

### `CMakePresets.json`

- `"version": 3`.
- Скрытый базовый configure-пресет `base`: `binaryDir` = `${sourceDir}/build/${presetName}`, `CMAKE_EXPORT_COMPILE_COMMANDS` = `ON`. Генератор не указывать.
- Configure-пресеты `debug` (`CMAKE_BUILD_TYPE=Debug`) и `release` (`CMAKE_BUILD_TYPE=Release`), оба наследуют `base`.
- Build-пресеты `debug` и `release`, ссылающиеся на одноимённые configure-пресеты.
- Test-пресеты пока не добавлять (их добавит следующая подзадача).

### `README.md`

Коротко по-русски: что это за проект (одна фраза), требования (CMake ≥ 3.22, GCC ≥ 11 или Clang ≥ 14), команды сборки и запуска через пресеты.

## Ограничения

- Исходники в UTF-8, перевод строки LF, отступ 4 пробела.
- Классы — `PascalCase`, функции и переменные — `camelCase`, пространства имён — `lower_case`, имена файлов совпадают с именем класса или сущности (`Version.hpp`).
- Каждый заголовок начинается с `#pragma once`.
- Не устанавливай системные пакеты сам. Если чего-то не хватает, напиши в отчёте, что именно и какой командой это поставить.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, а также всё за пределами каталога `Platform`.

## Критерии приёмки

Все команды выполняются из каталога `Platform`:

```bash
cmake --preset debug
cmake --build --preset debug
./build/debug/bin/platform_server     # вывод: Platform server 0.0.1
./build/debug/bin/platform_client     # вывод: Platform client 0.0.1
cmake --preset release
cmake --build --preset release
```

- Сборка проходит без ошибок и без предупреждений компилятора.
- Смени в корневом `CMakeLists.txt` версию на `0.0.2`, пересобери и убедись, что оба бинарника печатают `0.0.2`. Затем верни `0.0.1`.
- `cmake -S . -B .` завершается понятной ошибкой про in-source build (созданные этой командой файлы `CMakeCache.txt` и `CMakeFiles/` в корне удали).

## Отчёт

Ответь строго в таком формате:

1. **Созданные и изменённые файлы** — список путей.
2. **Команды и вывод** — каждая команда из критериев приёмки и её вывод (длинный вывод сборки можно сократить до последних строк).
3. **Отклонения от задания** — что и почему сделано иначе. Если отклонений нет, так и напиши.
4. **Проблемы и вопросы** — что не получилось или осталось неясным.
5. **Окружение** — `cmake --version`, версия компилятора, дистрибутив Linux.
