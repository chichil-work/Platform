# Этап 5 · Подзадача 2 — Ядро и протокол под MSVC

## Цель

`kernel`, `protocol` и общая часть модуля `trade` собираются под Windows компилятором MSVC, их 69 тестов проходят. Клиента под Windows ещё нет, это 5.4.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. На Linux собирается GCC 13 и 15.
- Сборку без сервера включает `PLATFORM_BUILD_SERVER=OFF`, под Windows это значение по умолчанию (5.1).
- Пресеты для Linux лежат в `CMakePresets.json`: `debug`, `release`, `asan`, `tsan`.
- `cmake/PlatformWarnings.cmake` уже даёт MSVC флаги `/W4 /permissive-` и `/WX` при `PLATFORM_WARNINGS_AS_ERRORS`.
- `client/src/main.cpp` и `client/src/UserFilesLinux.cpp` обращаются к функциям Linux и под Windows не собираются.
- Сервер и клиент сверяют схемы по отпечатку: SHA-256 от `kernel::describeSchema` (D-064).

## Зависимости

5.1. На Windows-машине установлены Build Tools: `docs/guide.html`, раздел «Машина с Windows».

## Решения, под которые написана задача

- **D-107.** Windows 10 (1903+) и 11, только x64.
- **D-109.** Visual Studio 2026 Build Tools. Библиотеки даёт vcpkg по `vcpkg.json` с закреплёнными версиями. Они вкомпонованы в программу, библиотека C++ — общая: триплет `x64-windows-static-md`. Каталог сборки — на диске `C:`.
- **D-110.** Исходники и весь текст внутри программ — UTF-8. В общих файлах нет `#ifdef` по ОС.

## Что сделать

### Шаг 1. Библиотеки — `vcpkg.json`

`boost-asio` без возможностей по умолчанию, `gtest`, `openssl`, `protobuf`. `builtin-baseline` — коммит выпуска vcpkg 2026.10.16: `9eec002df1cd109f8f104cd966a763daf9751489`.

### Шаг 2. Пресеты — `CMakePresets.json`

1. Скрытый `windows-base`: генератор Ninja, условие «хост — Windows», `binaryDir` — `C:/platform-build/${presetName}`, `toolchainFile` — `$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake`. Переменные: предупреждения — ошибки, `PLATFORM_FETCH_DEPENDENCIES=OFF`, оба триплета vcpkg — `x64-windows-static-md`, `VCPKG_INSTALLED_DIR` — `C:/platform-build/vcpkg_installed` (один на все пресеты), `VCPKG_INSTALL_OPTIONS` — удалять промежуточные файлы после сборки библиотек.
2. `windows-debug` и `windows-release` с компилятором `cl`.
3. Пресеты сборки с теми же именами собирают только `platform_transport`, `platform_kernel_tests`, `platform_protocol_tests`, `platform_trade_tests`. Список уберёт 5.4.
4. Пресеты тестов — как у `debug`.

### Шаг 3. Общие флаги — `CMakeLists.txt`

При `MSVC` для всех целей, до `add_subdirectory`: `/utf-8` (нужен и созданному коду) и определения `_WIN32_WINNT=0x0A00`, `NOMINMAX`, `WIN32_LEAN_AND_MEAN`.

### Шаг 4. Ошибки сборки и тестов

Исправлять причину в общем коде, без веток по компилятору. Предупреждения не отключать.

Известная ошибка — `DateTime::parse`. Стандарт обещает для `std::chrono::minutes` только 29 бит. У MSVC это `int`, и сумма «дни + часы + минуты» переполняется примерно после 6053 года. Переводить дату в `TimePoint` (микросекунды, 64 бита) до сложения.

### Шаг 5. Отпечаток схемы — `protocol/tests/ProtocolTest.cpp`

В `FingerprintDependsOnlyOnRecordDescriptions` вместо проверки длины сравнить отпечаток с записанным значением: `6186edfa7049d5047b31bf5ac0d1824838733f302f4317d9d8814af8292ad67a`. Оно посчитано отдельно от программы, по тексту описания схемы. Если тест не проходит, искать причину, а не менять значение.

## Тесты

Новых тестов нет, в одном существующем проверка стала точнее. На Linux по-прежнему 145, под Windows 69.

## Ограничения

- Поведение на Linux не меняется.
- Clang, CI и `.gitattributes` — 5.3. Консоль, пути, манифест и файлы клиента — 5.4.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте, а не решать самому.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `.github/`, `client/`, `server/`, `storage/`.

## Критерии приёмки

Windows, окно `x64 Native Tools Command Prompt for VS`:

```bat
cmake --preset windows-debug && cmake --build --preset windows-debug && ctest --preset windows-debug
cmake --preset windows-release && cmake --build --preset windows-release && ctest --preset windows-release
```

- По 69 тестов, все проходят, предупреждений нет.
- Повторный `cmake --preset` не собирает библиотеки заново.

Linux:

```bash
cmake --preset release -DPLATFORM_WARNINGS_AS_ERRORS=ON && cmake --build --preset release && ctest --preset release
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
```

- 145 тестов, все проходят, `Skipped` нет (нужна переменная `PLATFORM_TEST_POSTGRES`).

## Отчёт

Сохранить в `reports/stage-5/02-msvc-core.md`:

1. **Файлы** — изменённые.
2. **Команды и вывод** — итог каждой команды приёмки. Если сборка и тесты не запускались, так и написать.
3. **Что пришлось исправить** — какая ошибка, в чём причина.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
