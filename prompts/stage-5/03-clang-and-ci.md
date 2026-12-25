# Этап 5 · Подзадача 3 — Clang и CI на Windows

## Цель

То, что в 5.2 собирается MSVC, собирается и Clang. CI при каждом push собирает под Windows все три пресета и запускает тесты.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень репозитория — каталог `Platform`.
- `CMakePresets.json`: `windows-debug` и `windows-release` (MSVC) наследуют `windows-base`, библиотеки vcpkg ставятся в `C:/platform-build/vcpkg_installed`. Пресеты сборки собирают `platform_transport` и три программы тестов, 69 тестов.
- `cmake/PlatformWarnings.cmake` различает «GNU или Clang» и `MSVC`. Для `clang-cl` верно и то и другое: `CMAKE_CXX_COMPILER_ID` — `Clang`, `MSVC` — истина.
- `.github/workflows/ci.yml`: задание `build` на двух версиях Ubuntu и `format`.
- Первая сборка библиотек занимает около 35 минут.

## Зависимости

5.2. На Windows-машине установлены Build Tools: `docs/guide.html`, раздел «Машина с Windows».

## Решения, под которые написана задача

- **D-107.** MSVC и Clang, CI при каждом push.
- **D-109.** Clang — из Visual Studio 2026 (`clang-cl`), библиотеки общие с MSVC.

## Что сделать

### Шаг 1. Пресет — `CMakePresets.json`

`windows-clang` — как `windows-release`, но компилятор `$env{VCINSTALLDIR}Tools/Llvm/x64/bin/clang-cl.exe`, тип `FILEPATH`. Одного имени `clang-cl` мало: `vcvars64.bat` добавляет свой Clang в конец `PATH`, и отдельно установленный LLVM оказывается раньше. В образе GitHub это Clang 20, а стандартная библиотека MSVC требует 22.

Пресеты сборки и тестов — с тем же именем и списком целей.

### Шаг 2. Предупреждения — `cmake/PlatformWarnings.cmake`

- Общий список для GCC и Clang: всё нынешнее, кроме `-Wall` и `-Wextra`.
- `MSVC` проверять первым: `/W4 /permissive-`, для `clang-cl` ещё общий список, `/WX` при `PLATFORM_WARNINGS_AS_ERRORS`. `-Wall` для `clang-cl` не передавать: там это все предупреждения, какие есть.
- Иначе GNU и Clang: `-Wall -Wextra`, общий список, `-Werror`. Флаги GCC и их порядок не меняются.

Предупреждения в своём коде исправлять. Код, созданный Protobuf, не наш: для `platform_protocol_proto` при Clang добавить `-Wno-invalid-offsetof`.

### Шаг 3. Концы строк — `.gitattributes`

`* text=auto eol=lf`.

### Шаг 4. CI — `.github/workflows/ci.yml`, задание `windows` на `windows-2025`

1. Найти Visual Studio через `vswhere`, выполнить `vcvars64.bat` и передать изменённые переменные следующим шагам через `GITHUB_ENV`. Метку `windows-2025-vs2026` не брать: её выводят из употребления.
2. Кэш — каталог `C:/platform-build/vcpkg_installed`, действия `actions/cache/restore` и `actions/cache/save`. Ключ — версия образа (`ImageVersion`) и хеш `vcpkg.json` с `CMakePresets.json`, запасной ключ — `vcpkg-`: vcpkg сам пересоберёт только устаревшее. Собственный кэш vcpkg выключить: `VCPKG_BINARY_SOURCES=clear`.
3. Настроить `windows-debug` и сразу сохранить кэш, если точного совпадения ключа не было. Упавший тест не должен стоить повторной сборки библиотек.
4. Собрать и проверить каждый пресет отдельным шагом. Шаги `windows-release` и `windows-clang` выполняются, даже если упал предыдущий пресет.

## Тесты

Новых нет. Под Windows 69 в каждом пресете, на Linux 145.

## Ограничения

- Чужие действия в CI — только из `actions/`.
- Клиент под Windows не собирать, это 5.4.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте, а не решать самому.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `client/`, `server/`, `storage/`, задания CI `build` и `format`.

## Критерии приёмки

Windows, окно `x64 Native Tools Command Prompt for VS`:

```bat
cmake --preset windows-clang && cmake --build --preset windows-clang && ctest --preset windows-clang
```

- 69 тестов, все проходят, предупреждений нет. Так же проходят `windows-debug` и `windows-release`.
- `CMAKE_CXX_COMPILER` в `CMakeCache.txt` указывает на Clang из Visual Studio, даже если в `PATH` раньше стоит другой.

Linux: `release` и `asan`, по 145 тестов, флаги компилятора прежние.

После push владельца:

- CI зелёный на обеих ОС;
- второй запуск не собирает библиотеки: в шаге `Install libraries and configure` нет строк `Building …`.

## Отчёт

Сохранить в `reports/stage-5/03-clang-and-ci.md`:

1. **Файлы** — изменённые.
2. **Команды и вывод** — итог каждой команды приёмки. Что не запускалось, так и написать.
3. **Предупреждения** — какие нашёл Clang и как исправлены.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
