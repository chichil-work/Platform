# Отчёт: этап 6, подзадача 7 «Модули отдельно от платформы»

Промпт: [prompts/stage-6/07-modules-with-package.md](../../prompts/stage-6/07-modules-with-package.md). Дата: 2026-12-28.

`platform-modules` собирается с готовой платформой и проверяется своим CI. Платформа собирается без каталога `modules/`.

## 1. Файлы

Репозиторий модулей:

- `CMakeLists.txt`, `CMakePresets.json`, `cmake/ModuleTesting.cmake` — самостоятельная сборка с `find_package(Platform)` и тесты;
- `.github/workflows/ci.yml`, `.github/scripts/get-platform.sh` — новые: CI с выпущенной платформой и с предварительным пакетом;
- `trade/CMakeLists.txt`, `trade/tests/CMakeLists.txt` — тесты только по `BUILD_TESTING`;
- `trade/tests/TradeModuleTest.cpp`, `TradeServerModuleTest.cpp` — модуль загружается по файлу, без внутренностей платформы;
- `trade/tests/TradeUpgradeTest.cpp` — переписан: управляет сервером из пакета командами;
- `trade/tests/version1/` — новый: замороженный модуль `trade` 1.0.0 для теста обновления;
- `README.md`, `.clang-format`, `.clang-tidy`, `.editorconfig`, `.gitignore`.

Платформа:

- `CMakeLists.txt`, `cmake/PlatformTesting.cmake`, `server/CMakeLists.txt`, `client/CMakeLists.txt` — без модулей и `PLATFORM_MODULE_DIRS`;
- `.github/workflows/ci.yml` — без сабмодуля и `MODULES_TOKEN`;
- `.clang-tidy`, `README.md`, `.vscode/tasks.json` (задача `Platform: install`, сервер и клиент запускаются из `~/platform-dev/platform`), `.vscode/launch.json`;
- `docs/guide.html`, `docs/admin.html`, `docs/architecture.html`, `CLAUDE.md`.

Код `kernel`, `passport`, `protocol`, `storage`, `server` и `client` и описания Record модуля `trade` не менялись.

## 2. Команды и вывод

Платформа. Было 116 тестов в Linux и 53 в Windows; тесты `trade` ушли к модулям, четыре в Linux и один в Windows:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15, чистая копия без `modules/` | `release` | 0 | 112 из 112 |
| Ubuntu 26.04, GCC 15 | `asan` | 0 | 112 из 112 |
| Ubuntu 26.04, GCC 15 | `tsan` | 0 | 36 из 36 |
| Ubuntu 24.04, GCC 13.3 | `release` | 0 | 112 из 112 |
| Ubuntu 24.04, GCC 13.3 | `asan` | 0 | 112 из 112 |
| Windows, MSVC | `windows-debug` | 0 | 52 из 52 |
| Windows, MSVC | `windows-release` | 0 | 52 из 52 |
| Windows, Clang | `windows-clang` | 0 | 52 из 52 |

Модули с пакетом, собранным из этих же исходников:

| Где | Пресет | Предупреждений | Тесты | `check-modules` |
|---|---|---|---|---|
| Ubuntu 26.04 | `release` | 0 | 4 из 4 | «trade 2.0.0: годен» |
| Ubuntu 26.04 | `asan` | 0 | 4 из 4 | «trade 2.0.0: годен» |
| Ubuntu 24.04 | `release` | 0 | 4 из 4 | «trade 2.0.0: годен» |
| Ubuntu 24.04 | `asan` | 0 | 4 из 4 | «trade 2.0.0: годен» |
| Windows, MSVC | `windows-release` | 0 | 1 из 1 | сервера нет |
| Windows, MSVC | `windows-debug` | 0 | 1 из 1 | сервера нет |

Платформа, поставленная из каталога сборки командой `cmake --install`, на Ubuntu 26.04:

| Что сделано | Результат |
|---|---|
| модули собраны с ней и поставлены в неё | «trade 2.0.0: годен» |
| `create-infobase`, `add-demo-data`, `run`, `server-info` клиента, `stop` | код 0, база готова, клиент видит сервер |
| платформа поставлена ещё раз поверх | модули на месте и годны |
| модули поставлены в каталог сборки, для отладки | «trade 2.0.0: годен» |

В Windows установка платформы, сборка и установка модулей и повторная установка прошли, код 0.

`get-platform.sh`, `gh` заменён заглушкой:

| Случай | Результат |
|---|---|
| выпущенной версии нет | сообщение, `found=false`, код 0 |
| релиз `dev`, выпущенная версия | пакеты распакованы, контрольные суммы сошлись |
| архив испорчен | код 1 |

Перенос модулей и удаление сабмодуля проверены командами git на временных репозиториях: правки модулей не потеряны, в платформе не остаётся ни `modules`, ни `.gitmodules`, ни настроек сабмодуля. Оба `ci.yml` — верный YAML, формат чистый в обоих репозиториях.

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- CI модулей на GitHub ещё не запускался: он заработает с первым push в `platform-modules`.
- Выпущенной версии платформы нет, поэтому задания `Platform release` пока ничего не собирают и сообщают об этом. Проверяет модули предварительный пакет.
- Два сервера, запущенные впервые одновременно с одним PostgreSQL, оба создают общий список баз, и один завершается с ошибкой. В тестах такие запуски идут по очереди. В работе это возможно, только если впервые запустить два сервера сразу.
- Модуль, который зависит от `trade`, собирается пока только рядом с ним, в `platform-modules`: заголовков `trade` в пакете нет. Это часть 6.9. Архивы самих модулей — 6.10.
- D-130 ждёт решения владельца.
