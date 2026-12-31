# Отчёт: этап 7, подзадача 1 «Qt в сборке и CI»

Промпт: [prompts/stage-7/01-qt-build.md](../../prompts/stage-7/01-qt-build.md). Дата: 2026-12-31.

Появились библиотека `platform_ui`, программа `platform_desktop` с окном версии и два теста окон без экрана. Сервер, консольный клиент и загрузчик от Qt не зависят.

## 1. Файлы

- новые: `ui/CMakeLists.txt`, `ui/src/` (`MainWindow`, `QtExecutor`, `Translations`, `main.cpp`), `ui/tests/` (`TestMain.cpp`, `MainWindowTest.cpp`, `QtExecutorTest.cpp`);
- `CMakeLists.txt` — опция `PLATFORM_BUILD_DESKTOP`, поиск Qt;
- `CMakePresets.json` — `tsan` без окон, путь к Qt в Windows;
- `.github/workflows/ci.yml`, `.clang-tidy`, `README.md`;
- `docs/architecture.html`, `docs/guide.html`.

## 2. Команды и вывод

| Проверка | Результат |
|---|---|
| Ubuntu 26.04, GCC 15: `release`, `asan` | 130 из 130 в каждом |
| Ubuntu 26.04, GCC 15: `tsan` (без окон) | 41 из 41 |
| Ubuntu 24.04, GCC 13.3, Qt 6.4: `release`, `asan` | 130 из 130 в каждом |
| Windows: `windows-debug`, `windows-release`, `windows-clang` | 61 из 61 в каждом |
| Без Qt (образ `platform24`): `cmake --preset debug` | останавливается и называет пакеты, раздел руководства и опцию |
| Там же с `-DPLATFORM_BUILD_DESKTOP=OFF` | сборка прошла, тесты не запускались |
| `ldd` на 26.04: `platform_server`, `platform_client`, `platform` | ни одной библиотеки Qt |
| `clang-format-18` | замечаний нет |
| Снимки `main-window.png`: Ubuntu 26.04 и Windows | русский текст виден |

Предупреждений компилятора нет. Окна (`platform_ui`, `platform_desktop` и тесты) добавляют к чистой сборке около 15 с: замер на стенде, 26.04, `release`, 4 потока.

## 3. Отклонения от задания

Отклонений в коде нет.

## 4. Что не проверялось

- CI не запускался: нужен коммит и push.
- Окно на настоящем экране Linux не открывалось. В Windows проверено только, что программа запускается из обычного PowerShell и у окна заголовок «Platform»; вид окна смотрит владелец.
- Модули (`platform-modules`) не собирались: открытые заголовки, пакет и команды сервера не менялись.

## 5. Замечания

- Исходники переехали из `Z:\ExampleCode\Learning\BusinessGood\` в `Z:\`. На стенде поправлены пути в `~/bin/check.sh`, `check24.sh`, `modules.sh` (прежние — рядом, `*.bak-oldpath`), кэши CMake пересозданы и на стенде, и в `C:\platform-build`.
- `check24.sh` теперь работает в образе `platform24-qt`, рецепт образа дополнен пакетами Qt.
- Если у владельца есть каталог сборки, настроенный по прежнему пути, CMake его не примет: один раз `cmake --preset ИМЯ --fresh` (CMake 3.24 и новее).
