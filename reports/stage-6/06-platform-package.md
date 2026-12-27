# Отчёт: этап 6, подзадача 6 «Пакет платформы и его выпуск»

Промпт: [prompts/stage-6/06-platform-package.md](../../prompts/stage-6/06-platform-package.md). Дата: 2026-12-27.

Платформа собирается в архив, с которым модуль пишут без её исходников. CI собирает и проверяет архивы при каждом push, а из ветки `dev` и по метке версии выкладывает их в репозиторий релизов.

## 1. Файлы

- `cmake/PlatformPackage.cmake` — новый: состав пакета, имя архива, тест;
- `cmake/PlatformCompiler.cmake` — новый: общие настройки сборки платформы и модулей, перенесены из корневого `CMakeLists.txt`;
- `package/PlatformConfig.cmake.in` — новый: то, что подключает `find_package(Platform)`;
- `package/example/` — новый: модуль `example` с карточкой `example_note`;
- `package/README.md` — новый: инструкция для разработчика модулей;
- `package/CheckPackage.cmake` — новый: тест `Package.BuildsModule`;
- `cmake/PlatformModules.cmake` — пути от своего каталога, постоянный путь поиска библиотек у модулей, `platform_install_modules`;
- `cmake/PlatformLibraries.cmake`, `cmake/PlatformUtf8.cmake`, `kernel/CMakeLists.txt`, `storage/CMakeLists.txt`, `CMakeLists.txt` — каталоги исходников не попадают в пакет;
- `.github/scripts/check-version-tag.sh`, `.github/scripts/publish-packages.sh` — новые: проверка метки версии и публикация;
- `.github/workflows/ci.yml` — запуск по меткам, сохранение архивов, задание `publish`;
- `README.md`, `.vscode/tasks.json`, `docs/guide.html` («Пакет платформы»), `docs/architecture.html`, `docs/admin.html`.

Код `kernel`, `storage`, `server` и `client` и каталог `modules/` не менялись.

## 2. Команды и вывод

Сборка и тесты:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15 | `release` | 0 | 116 из 116 |
| Ubuntu 26.04, GCC 15 | `asan` | 0 | 116 из 116 |
| Ubuntu 26.04, GCC 15 | `tsan` | 0 | 38 из 38 |
| Ubuntu 24.04, GCC 13.3 | `release` | 0 | 116 из 116 |
| Ubuntu 24.04, GCC 13.3 | `asan` | 0 | 116 из 116 |
| Windows, MSVC | `windows-debug` | 0 | 53 из 53 |
| Windows, MSVC | `windows-release` | 0 | 53 из 53 |
| Windows, Clang | `windows-clang` | 0 | 53 из 53 |

Размер архивов: Ubuntu `release` — 2 МБ, `asan` — 17–19 МБ, `windows-release` — 3 МБ, `windows-debug` — 6 МБ.

Чистые Ubuntu 24.04 и 26.04 в контейнерах: только программы из `package/README.md` и архив, исходников платформы нет. На обеих:

| Что сделано | Результат |
|---|---|
| пример собран и установлен по README | `libplatform_example.so`, `libplatform_example_server.so`, `module.conf` в `lib/modules/example` пакета |
| `check-modules` сервера из пакета | «example 1.0.0: годен» |
| `create-infobase demo` с `modules = example` | «Информационная база demo создана», код 0 |
| в пакете записан другой компилятор | сборка остановлена: «Этот пакет платформы и ваша сборка не подходят друг другу», показаны обе строки |

В архивах нет исходников платформы и путей к ним. В программе для Windows остались пути вида `C:\platform-build\…` из библиотек vcpkg.

Скрипты CI проверены на временном репозитории, `gh` заменён заглушкой, которая печатает команды:

| Метка | Результат |
|---|---|
| `v1.4.0`, первая | выпускается |
| `v1.4.1`, заголовки те же | выпускается |
| `v1.4.2`, заголовок изменён | отказ: «увеличьте второе число версии» |
| `v1.5.0` при версии 1.4.0 в `CMakeLists.txt`; `1.4.0` без `v` | отказ |

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- Первая публикация на GitHub упала: `read ./windows-debug: is a directory`. `upload-artifact` сохраняет путь от общего каталога, и архивы Windows пришли в подкаталогах, а заглушка проверялась на плоском каталоге. Теперь `publish-packages.sh` собирает архивы из подкаталогов и выкладывает их по именам. На стенде с той же раскладкой файлов в релиз уходят все шесть архивов и `SHA256SUMS`, для `dev` и для метки. Если архивов Windows или Ubuntu нет совсем, скрипт останавливается до публикации. На GitHub исправление ещё не проверено.
- Модуль, который зависит от другого модуля, например от `trade`, с пакетом пока не собрать: заголовков `trade` в нём нет. Это часть 6.7 и 6.9, до них такой модуль собирается вместе с платформой.
- У пакета нет лицензии. Перед первой передачей заказчику нужно решить, на каких условиях он отдаётся; вопрос записан в архитектуре.
- D-129 принято владельцем 2026-12-27.
