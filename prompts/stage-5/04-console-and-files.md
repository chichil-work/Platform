# Этап 5 · Подзадача 4 — Консоль, пути и файлы

## Цель

`platform_client` собирается и работает под Windows целиком: пароль вводится без отображения, русский текст не теряется на вводе и выводе, в аргументах и путях, черновики лежат в `%LOCALAPPDATA%`. Под Linux клиент ведёт себя как раньше.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень репозитория — каталог `Platform`.
- Цели клиента в `client/CMakeLists.txt`: `platform_client_core` (протокол, рабочее место, черновики), `platform_client_console` (диалог), программа `platform_client` (`src/main.cpp`).
- От Linux зависят два места. `client/src/main.cpp`: `isatty` и `termios`. `client/src/UserFilesLinux.cpp`: каталог черновиков и `FileLock` на `flock`; в заголовке `UserFiles.hpp` класс хранит `int descriptor_`.
- Пресеты сборки `windows-debug`, `windows-release` и `windows-clang` в `CMakePresets.json` собирают только перечисленные цели, клиента среди них нет.
- Корневой `CMakeLists.txt` для MSVC задаёт `/utf-8`, `NOMINMAX`, `WIN32_LEAN_AND_MEAN` и `_WIN32_WINNT=0x0A00`.
- Консоль читает команды в отдельном потоке (`Console::readLine`), а печатает из основного.

## Зависимости

5.3.

## Решения, под которые написана задача

- **D-110.** Внутри клиента весь текст в UTF-8. Программа и тесты объявляют UTF-8 своей кодировкой в манифесте. Ввод с клавиатуры читает функция Windows, которая отдаёт UTF-16. Код для ОС — в файлах `…Linux.cpp` и `…Windows.cpp`, нужный выбирает CMake; в остальных файлах нет ни `#ifdef` по ОС, ни типов ОС.
- **D-092.** Каталог черновиков каждой запущенной программы заблокирован, каталоги завершившихся забирает следующая.

## Что сделать

### Шаг 1. Манифест — `cmake/Utf8.manifest`, `cmake/PlatformUtf8.cmake`

- Манифест с одним параметром `activeCodePage` = `UTF-8`, пространство имён `http://schemas.microsoft.com/SMI/2019/WindowsSettings`.
- Функция `platform_use_utf8(target)`: под Windows добавляет манифест в исходники цели, CMake встроит его сам. На Linux ничего не делает.
- Вызвать её для `platform_client` и в `platform_add_test` (`cmake/PlatformTesting.cmake`).

### Шаг 2. Клавиатура и экран — `client/src/Terminal.hpp`, `TerminalLinux.cpp`, `TerminalWindows.cpp`

Класс `platform::client::Terminal`, состояние — в `struct State`, объявленной в заголовке и описанной в `.cpp`:

| Метод | Что делает |
|---|---|
| конструктор и деструктор | пока объект жив, `std::cout` и `std::cerr` принимают UTF-8 |
| `bool isInteractive() const` | вводит человек, а не файл или другая программа |
| `std::istream& input()` | ввод программы в UTF-8 |
| `std::optional<std::string> readHiddenLine()` | следующая строка `input()` без отображения; `nullopt` — конец ввода |

Linux: нынешний код из `main.cpp`, `input()` — это `std::cin`.

Windows:

- Консоль это или нет, показывает `GetConsoleMode` стандартного потока. Файл и канал читаются и пишутся обычными `std::cin`, `std::cout`, `std::cerr`: в них UTF-8.
- Ввод: свой `std::streambuf`, `underflow` читает строку через `ReadConsoleW`. Буфер — 16384 символа: строку длиннее буфера консоль набрать не даёт, даже Enter перестаёт работать. `\r` убрать. Ctrl+Z в начале строки — конец ввода.
- Вывод: свой `std::streambuf`, который пишет через `WriteConsoleW` при `flush` и после каждого `\n`; `\n` заменяется на `\r\n`. Кодировку консоли (`SetConsoleOutputCP`) не менять: её делят все программы окна.
- Скрытый ввод: снять `ENABLE_ECHO_INPUT` на время чтения и вернуть прежний режим.

В `main.cpp` объект `Terminal` создаётся первым и живёт до конца `main`. Ввод команд — `terminal.input()`.

### Шаг 3. Файлы — `UserFiles.hpp`, `UserFilesLinux.cpp`, `UserFilesWindows.cpp`

- `FileLock` хранит `std::unique_ptr<File>`, `struct File` описана в `.cpp` каждой ОС и закрывает файл в деструкторе.
- Windows: `CreateFileW` с `OPEN_ALWAYS` и разрешением другим читать, писать и удалять; `LockFileEx` на один байт. `tryTake` — с `LOCKFILE_FAIL_IMMEDIATELY`, занято — это `ERROR_LOCK_VIOLATION`.
- Каталог черновиков — `platform\drafts` в каталоге из переменной `LOCALAPPDATA`. Нет её или путь неполный — пустой путь, как в Linux без `HOME`.

### Шаг 4. Сборка — `client/CMakeLists.txt`, `CMakePresets.json`

- Файлы для ОС — `src/UserFiles${CMAKE_SYSTEM_NAME}.cpp`, `src/Terminal${CMAKE_SYSTEM_NAME}.cpp`.
- Убрать списки `targets` у трёх пресетов сборки Windows: собирается всё.
- В `README.md` исключить `*Windows.cpp` из команды `clang-tidy`: на Linux эти файлы не собираются.

## Тесты

Новых нет: тесты клиента перейдут на Windows в 5.5. Консоль проверяется вручную, см. критерии приёмки. Под Windows 69 тестов в каждом пресете, на Linux 145.

## Ограничения

- C++20, `clang-format` 18, комментарии на русском и только там, где код сам не объясняет причину.
- `windows.h` подключать только в файлах `…Windows.cpp`.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте, а не решать самому.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `server/`, `storage/`, `.github/`.

## Критерии приёмки

Windows, окно `x64 Native Tools Command Prompt for VS`, то же для `windows-release` и `windows-clang`:

```bat
cmake --preset windows-debug && cmake --build --preset windows-debug && ctest --preset windows-debug
```

69 тестов, предупреждений нет. Затем вручную, сервер — на Linux:

- `platform_client` без аргументов печатает справку по-русски, выбранная в окне кодировка не меняется;
- сертификат в каталоге с русским именем читается, а если файла нет, путь в ошибке напечатан верно;
- пароль с русскими буквами подходит и на экране не виден;
- `set title "Болт ёжик €"` и `save`, на Linux запись видна с тем же названием;
- клиента убили с несохранённым — следующий запуск это открывает; второй клиент, запущенный одновременно, чужих черновиков не видит;
- команды из файла (`< файл`) выполняются, вывод в файл (`> файл`) — в UTF-8.

Linux: `release` и `asan`, по 145 тестов, на GCC 13 и 15.

## Отчёт

Сохранить в `reports/stage-5/04-console-and-files.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — итог каждой команды и ручной проверки. Что не запускалось, так и написать.
3. **Отклонения от задания** — или «нет».
4. **Проблемы и вопросы.**
