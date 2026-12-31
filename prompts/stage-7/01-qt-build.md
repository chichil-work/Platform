# 7.1. Qt в сборке и CI

Решения D-142–D-151 приняты 2026-12-31.

## Цель

Платформа собирает программу с окном `platform_desktop` на Linux и в Windows. Тест рисует окно без экрана. Сервер, консольный клиент и загрузчик от Qt не зависят, и без Qt платформа собирается по-прежнему.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер (Linux), клиент (Linux и Windows), PostgreSQL доступен только серверу. Корень репозитория — каталог `Platform`.
- Клиент сейчас консольный: библиотека `platform::client_core` и программа `platform_client` в `client/`. Окон и Qt в проекте ещё нет.
- Ответы сети библиотека отдаёт через `platform::client::Executor` (`client/include/platform/client/AsyncConnection.hpp`): функция «поставь задачу в очередь моего потока». Зовут её из разных потоков, сама она задачу не выполняет и исключений не бросает, порядок задач сохраняется. У консоли это `TaskQueue`, у окон будет очередь событий Qt.
- Общие функции сборки — в `cmake/`: `platform_set_warnings`, `platform_enable_sanitizers`, `platform_use_utf8`, `platform_add_test`. Программы и `.dll` собираются в `bin`.
- `platform_add_test` узнаёт список тестов, запуская программу теста перед прогоном (`DISCOVERY_MODE PRE_TEST`). Свойства CTest, в том числе переменные среды, при этом ещё не действуют.
- Пресеты Windows берут библиотеки из vcpkg. Qt берётся не оттуда, а готовой сборкой из `C:\Qt\6.10.3\msvc2022_64`.
- Qt на Ubuntu — пакеты `qt6-base-dev` и `qt6-translations-l10n`: 6.4.2 на 24.04, 6.10.2 на 26.04. Для окон без экрана нужен ещё шрифт с русскими буквами, `fonts-dejavu-core`.

Проверено архитектором 2026-12-31 на пробном проекте с нашими флагами: Ubuntu 26.04 (GCC 15) и 24.04 (GCC 13.3), сборки Release и `asan`, и Windows (MSVC Debug и Release, clang-cl). Предупреждений нет, `asan` утечек в Qt не находит. Код и CMake ниже взяты оттуда. Вместе с остальной платформой, в CI и на настоящем экране это ещё не собиралось и не запускалось.

## Зависимости

Этап 6.

## Решения, под которые написана задача

- **D-142** — Qt Widgets не старше 6.4 по возможностям: того, что появилось позже, код не использует. Qt подключается динамически.
- **D-143** — тексты окон русские, через `tr()`. Числа без склонения.
- **D-144** — окна — отдельная программа `platform_desktop`, консольный клиент остаётся без Qt.
- **D-145** — окна лежат в библиотеке `platform_ui`, ответы сети приходят через очередь Qt.
- **D-151** — окна проверяются с `QT_QPA_PLATFORM=offscreen`, картинки попиксельно не сравниваются, под `tsan` окна не собираются.
- **D-098** — одно правило — один тест.

## Что сделать

### Шаг 1. Опция и поиск Qt

`CMakeLists.txt`:

- `option(PLATFORM_BUILD_DESKTOP "Собирать клиента с окнами, нужен Qt" ON)`;
- с ней — `find_package(Qt6 6.4 COMPONENTS Widgets)` рядом с остальными `find_package`. Qt не найден — `FATAL_ERROR`: назвать пакеты Ubuntu, раздел «Машина с Windows» в `docs/guide.html` и опцию `-DPLATFORM_BUILD_DESKTOP=OFF`;
- `add_subdirectory(ui)` после `client`.

`CMakePresets.json`:

- `tsan`: `"PLATFORM_BUILD_DESKTOP": "OFF"`;
- `windows-base`: `"CMAKE_PREFIX_PATH": "C:/Qt/6.10.3/msvc2022_64"`.

### Шаг 2. Библиотека окон

Каталог `ui/`, цель `platform_ui` с алиасом `platform::ui`, пространство имён `platform::ui`. Пока она статическая: разделяемой с открытым API её сделает 7.2. Файлы — в `ui/src`.

- `AUTOMOC` включить только целям из `ui/`, не всему проекту.
- `target_compile_definitions(platform_ui PUBLIC QT_NO_KEYWORDS)`: слова `signals`, `slots` и `emit` не должны стать макросами рядом с Boost и Protobuf. В коде — `Q_SIGNALS`, `Q_SLOTS`, `Q_EMIT`.
- Зависимости: `platform::client_core`, `Qt6::Widgets`.

`QtExecutor.hpp`:

```cpp
// Очередь событий Qt для AsyncConnection и Workspace (D-096): задачи выполняются по одной в потоке
// context. Он должен жить дольше соединений, обычно это QApplication. Исключение задачи Qt через
// свой цикл не пропускает, поэтому его текст получает failed, а следующие задачи выполняются.
client::Executor qtExecutor(QObject& context, std::function<void(const std::string&)> failed);
```

Внутри — `QMetaObject::invokeMethod(&context, задача, Qt::QueuedConnection)`. Перехватывается `std::exception`.

`Translations.hpp`:

```cpp
// Русские подписи стандартных кнопок Qt, русские даты и числа. false - файла qtbase_ru нет: окна
// работают, но стандартные кнопки подписаны по-английски.
bool useRussian(QApplication& application);
```

`QLocale::setDefault` с русским языком, затем `QTranslator` с `qtbase` из `QLibraryInfo::path(QLibraryInfo::TranslationsPath)`.

`MainWindow.hpp` — наследник `QMainWindow` с `Q_OBJECT`. Заголовок «Platform», посередине — «Версия клиента: 0.0.1». Версию получает в конструкторе. Начальный размер 960×600: окно должно помещаться на экране 1366×768.

### Шаг 3. Программа

`ui/src/main.cpp`, цель `platform_desktop`:

- `add_executable(platform_desktop WIN32 …)`: под Windows рядом не появляется окно консоли;
- `platform_use_utf8`, `platform_set_warnings`, `platform_enable_sanitizers`, как у других программ;
- `QApplication`, `useRussian`, окно с `kernel::version()`, `QApplication::exec()`.

Аргументов и подключения к серверу пока нет, это 7.3.

### Шаг 4. Библиотеки Qt в Windows

Программа ищет `.dll` рядом с собой, а тесты запускаются ещё до того, как CTest задаст переменные среды. Поэтому в `ui/CMakeLists.txt`, только для Windows:

- цель `platform_qt_files` копирует в `bin` файлы `$<TARGET_FILE:Qt6::Core>`, `Qt6::Gui` и `Qt6::Widgets`, `platform_ui` от неё зависит. В Debug это сами собой отладочные `Qt6Cored.dll` и другие;
- рядом создаётся `bin/qt.conf`: по нему Qt находит свои модули вывода окон и переводы.

```cmake
get_target_property(qmake Qt6::qmake IMPORTED_LOCATION)
cmake_path(GET qmake PARENT_PATH qtBin)
cmake_path(GET qtBin PARENT_PATH qtRoot)
file(WRITE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/qt.conf" "[Paths]\nPrefix = ${qtRoot}\n")
```

Это только для каталога сборки. В пакет `platform_desktop`, Qt и `qt.conf` не входят: `cmake/PlatformPackage.cmake` не меняется, поставка с окнами — 7.11.

### Шаг 5. CI

`.github/workflows/ci.yml`:

- Ubuntu: `qt6-base-dev qt6-translations-l10n fonts-dejavu-core` отдельным шагом для всех пресетов, кроме `tsan`. Так `tsan` заодно проверяет, что платформа собирается на машине без Qt;
- Windows: Qt 6.10.3 в `C:\Qt` ставит `aqt` 3.3.0, командами из `docs/guide.html`, раздел «Qt» машины с Windows. Хеш `aqt.exe` сверяется, не совпал — шаг падает. `C:\Qt` хранить в кэше отдельно от библиотек vcpkg, ключ — версия Qt и состав архивов;
- проверка формата: добавить `ui` в список каталогов.

В `.clang-tidy` добавить `ui` в `HeaderFilterRegex`. В `README.md`, «Требования», — строка о Qt и об опции.

## Тесты

`ui/tests`, программа `platform_ui_tests` через `platform_add_test`, идёт на обеих ОС. Своя `main` в `TestMain.cpp`: до создания `QApplication` задаёт `QT_QPA_PLATFORM=offscreen`, а если макрос `PLATFORM_TEST_FONTS` не пуст — ещё и `QT_QPA_FONTDIR`. Макрос задаёт CMake: в Windows — каталог `Fonts` из `SystemRoot` с прямыми чертами, на Linux — пустая строка. Без этого Qt без экрана в Windows рисует вместо букв квадраты, а тест проходит.

- `QtExecutor.RunsTasksInOrderInThreadOfContext`. Задачи ставит другой поток. До обработки событий не выполнено ничего, после — все по порядку и в потоке теста. Одна бросает исключение: его текст пришёл в `failed`, остальные выполнены.
- `MainWindow.ShowsVersionInRussian`:
  - `useRussian` вернула `true`, кнопка `Cancel` у `QDialogButtonBox` подписана «Отмена». Символ `&` перед сравнением убрать;
  - в окне видна переданная версия;
  - в шрифте окна есть русские буквы: `QFontMetrics::inFont` для «Ж»;
  - снимок `QWidget::grab()` сохранён в `screenshots/main-window.png` каталога сборки. С образцом он не сравнивается.

## Ограничения

- C++20, `clang-format` 18, строка до 100 символов, UTF-8, LF. Комментарии русские, короткие, только где без них непонятно.
- Код для одной ОС — без `#ifdef`: в CMake или в отдельном файле с `${CMAKE_SYSTEM_NAME}` в имени.
- В CMake — только `target_*`, без `include_directories` и `file(GLOB)`.
- `kernel`, `passport`, `protocol`, `storage`, `server` и `client` о Qt не знают и не меняются.
- Предупреждения не отключать. Если предупреждает код, созданный `moc`, или заголовок Qt, — написать в отчёте.

## Не трогать

`docs/`, `prompts/`, `.vscode/`, `CLAUDE.md`, `cmake/PlatformPackage.cmake`, `package/`, протокол, номер версии, репозиторий `platform-modules`.

## Критерии приёмки

1. Все прежние и новые тесты зелёные, предупреждений нет:

   ```bash
   cmake --preset release -DPLATFORM_WARNINGS_AS_ERRORS=ON && cmake --build --preset release && ctest --preset release
   ```

   То же с `asan` на Ubuntu 26.04 и 24.04, `tsan` на 26.04, в Windows — `windows-debug`, `windows-release` и `windows-clang`.
2. На машине без Qt `cmake --preset debug` называет, что поставить, а с `-DPLATFORM_BUILD_DESKTOP=OFF` всё собирается.
3. От Qt зависит только `platform_desktop`. На Linux команда печатает три нуля:

   ```bash
   for p in platform_server platform_client platform; do ldd build/release/bin/$p | grep -c Qt6; done
   ```

4. Состав пакета прежний, тест `Package.BuildsModule` зелёный.
5. `platform_desktop` открывает окно с версией на Linux и в Windows, без окна консоли. Проверяет человек с экраном.
6. На снимках `main-window.png` с обеих ОС виден русский текст.
7. `clang-format-18 --dry-run --Werror` замечаний не даёт.

## Отчёт

`reports/stage-7/01-qt-build.md`: файлы, команды и вывод, отклонения от задания, проблемы и вопросы. Отдельно — на сколько выросло время сборки и что из критериев не проверялось. Если CI не запускался, так и написать.
