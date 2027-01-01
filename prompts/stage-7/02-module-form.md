# 7.2. Опыт: форма из модуля

## Цель

Клиентская библиотека тестового модуля отдаёт элемент окна, и `platform_desktop` показывает его. Библиотека с чужим ключом сборки не загружается. Сервер и консольный клиент работают с таким модулем без Qt.

Это опыт: проверяется, проходят ли классы Qt через границу библиотек на Linux и в Windows. Что не сработало — в отчёт, это меняет план этапа.

## Контекст

- Проект — платформа на C++20: сервер (Linux), клиент (Linux и Windows). Корень репозитория — `Platform`.
- Модуль — каталог `lib/modules/ИМЯ`: библиотеки и паспорт `module.conf`. Частей две: общая (`PLATFORM_SHARED_MODULE`, `kernel/include/platform/kernel/ModuleEntry.hpp`) и серверная. Функции сборки — `cmake/PlatformModules.cmake`, ключ сборки — `cmake/PlatformBuildKey.cmake`.
- Паспорт читает и сверяет `passport/` до загрузки кода модуля. Незнакомый ключ паспорта — ошибка.
- Клиент загружает модули в `client/src/ClientModules.cpp`, сервер — в `server/src/InstalledModules.cpp`.
- Окна после 7.1 — статическая `platform_ui` в `ui/src` и программа `platform_desktop`.
- `kernel` и `storage` — разделяемые библиотеки. Protobuf, OpenSSL и код сети через границу с модулем не проходят.
- Тестовый модуль `sample`: общая часть в `kernel/tests/sample`, серверная в `server/tests/sample`, собирается в `test-modules/sample` каталога сборки.

## Зависимости

7.1.

## Решения, под которые написана задача

- **D-149** — у модуля есть необязательная клиентская часть: своя библиотека, точка входа, функция CMake и ключ сборки с заголовками `platform_ui` и версией Qt. Сервер и консоль её не загружают. Ошибка в форме модуля — предупреждение, а не отказ.
- **D-118** — граница платформы и модуля: макрос экспорта, ключ сравнивается точно, библиотека не выгружается.
- **D-128** — клиент берёт модули только из `../lib/modules`.
- **D-151** — окна проверяются без экрана, под `tsan` не собираются.

## Что сделать

### Шаг 1. Две библиотеки в `ui/`

- `platform_ui` (`platform::ui`) — **разделяемая**, открытые заголовки в `ui/include/platform/ui`, зависит только от `platform::kernel` и `Qt6::Widgets`. `platform_export_header`, `platform_hide_symbols`, `platform_build_key(platform_ui ui BASE kernel EXTRA qt:X.Y)`. С `client_core` она не компонуется: иначе код Protobuf окажется и в библиотеке, и в программе.
- `platform_desktop_core` — статическая, внутренняя: `MainWindow`, `QtExecutor`, `Translations` и загрузка клиентских частей. Зависит от `platform::ui` и `platform::client_core`. С ней компонуются программа и тесты.

`platform_build_key` получает необязательный аргумент `EXTRA` — строку в конец ключа.

Открытые заголовки:

- `ModuleElement.hpp` — `class ModuleElement : public QWidget` с `Q_OBJECT` и сигналом `messagePosted(const QString&)`;
- `ModuleForms.hpp` — интерфейс с `virtual ModuleElement* createElement(QWidget& parent) const = 0`, деструктор не встроенный;
- `ModuleEntry.hpp` — `PLATFORM_CLIENT_MODULE(name, type)`: ключ `PLATFORM_UI_BUILD_KEY` и функция `platform_client_module_name`, возвращающая `const ModuleForms*`.

### Шаг 2. Паспорт

- Необязательные ключи `client_library`, `client_sha256`, `client_key` (`Passport::client`).
- `Host::clientKey`. Без него (сервер, консоль, поставка) ключи читаются, но файл и ключ не проверяются.
- Причины, по которым не подошла клиентская часть, — отдельно (`clientProblems`): общая часть модуля от них не страдает.
- `loadCatalog` принимает необязательный `TakeClientPart`. Он вызывается после общей части, если клиентская подошла; исключение попадает в `clientProblems`.
- `loadClientModules` принимает необязательные ключ и `TakeClientPart`.

### Шаг 3. CMake

- `platform_add_client_module(name target)` — по образцу серверной. Ключа `ui` нет (сборка без окон или пакет) — `FATAL_ERROR` с причиной.
- `platform_write_passports`, `WriteModulePassport.cmake` и `platform_install_modules` знают клиентскую часть.

### Шаг 4. Окно

- `loadForms(каталог)` — формы загруженных модулей и тексты причин, по которым клиентские части не загружены.
- `MainWindow::addModuleElement` создаёт элемент в отдельном виджете-обёртке. Исключение или `nullptr` — обёртка удаляется, в окне предупреждение.
- `messagePosted` показывается в строке состояния.
- `main.cpp` берёт каталог `passport::defaultModulesFolder()`.

### Шаг 5. Клиентская часть `sample`

`ui/tests/sample`: цель `platform_sample_module_client` (`SHARED`, `AUTOMOC`), свой наследник `ModuleElement` с `Q_OBJECT`, полем ввода и кнопкой. Кнопка посылает `messagePosted`. Если у `parent` есть свойство `sampleFail`, `createElement` бросает `std::runtime_error`.

## Тесты

- `passport`: паспорт с клиентской частью читается; чужой `client_key` даёт причину в `clientProblems`, `problems` пуст; без `Host::clientKey` причин нет. Идёт и под `tsan`.
- `ui`: элемент из `sample` виден в окне, ввод и кнопка дают текст в строке состояния, снимок `screenshots/module-element.png`. Исключение из библиотеки модуля ловится; окно переживает форму, которая бросает. Копия `sample` с чужим `client_key`: форм нет, причина названа, общая часть загружена.

## Ограничения

Как в 7.1: C++20, `clang-format` 18, код для ОС без `#ifdef`, комментарии русские и короткие, предупреждения не отключать.

## Не трогать

`docs/`, `prompts/`, `.vscode/`, `CLAUDE.md`, протокол, номер версии. `platform_ui` в пакет (7.10) и клиентская библиотека в поставку (7.11) не входят.

## Критерии приёмки

1. Все тесты зелёные без предупреждений: `release` и `asan` на Ubuntu 26.04 и 24.04, `tsan` на 26.04, `windows-debug`, `windows-release`, `windows-clang`.
2. Пакет и `platform-modules` собираются и проходят тесты (`Package.BuildsModule`, `~/bin/modules.sh`).
3. На машине без Qt `platform_server check-modules` и `platform_client` берут `sample`, собранный с клиентской частью.
4. Если скопировать `test-modules/sample` в `lib/modules` сборки, `platform_desktop` показывает элемент модуля. Проверяет человек.
5. `clang-format-18 --dry-run --Werror` замечаний не даёт.

## Отчёт

`reports/stage-7/02-module-form.md`: файлы, команды и вывод, что в опыте не сработало, что не проверялось.
