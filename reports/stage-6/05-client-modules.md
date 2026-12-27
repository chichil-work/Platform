# Отчёт: этап 6, подзадача 5 «Модули на клиенте»

Промпт: [prompts/stage-6/05-client-modules.md](../../prompts/stage-6/05-client-modules.md). Дата: 2026-12-27.

Клиент загружает общие части модулей из `lib/modules` рядом со своей программой, на Linux и в Windows. Паспорта сверяет и модули загружает тот же код, что на сервере.

## 1. Файлы

- `passport/include/platform/passport/ModuleLoader.hpp`, `passport/src/ModuleLoader.cpp` — новые: загрузка каталога и отчёт о каждом модуле, перенесены с сервера;
- `passport/src/ProgramFile.hpp`, `ProgramFileLinux.cpp`, `ProgramFileWindows.cpp` — новые: путь к программе;
- `client/include/platform/client/ClientModules.hpp`, `client/src/ClientModules.cpp` — новые: модули клиента и схема базы из них;
- `client/src/Console.{hpp,cpp}`, `client/src/main.cpp` — консоль получает `SchemaOf`;
- `client/src/ClientModules.hpp` — удалён;
- `server/src/InstalledModules.{hpp,cpp}`, `CommandLine.cpp`, `ConfiguredModules.cpp`, `Settings.hpp`, `main.cpp` — сервер пользуется общей загрузкой, вывод команд прежний;
- `cmake/PlatformModules.cmake` — удалены `platform_link_client_modules`, созданный `clientModules()` и копирование DLL к программе;
- `client/CMakeLists.txt`, `client/tests/CMakeLists.txt`, `passport/CMakeLists.txt`;
- `client/tests/ClientModulesTest.cpp` — новый; `server/tests/SampleModules.hpp`, `ConsoleClientTest.cpp`, `ConfiguredModulesTest.cpp` — берут модули через `loadClientModules`;
- `docs/admin.html` («Клиент на другом компьютере с Windows», таблица ошибок), `docs/guide.html`, `docs/architecture.html`.

`modules/` не менялся.

## 2. Команды и вывод

Сборка и тесты:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15 | `release` | 0 | 115 из 115 |
| Ubuntu 26.04, GCC 15 | `asan` | 0 | 115 из 115 |
| Ubuntu 26.04, GCC 15 | `tsan` | 0 | 38 из 38 |
| Ubuntu 24.04, GCC 13.3 | `release` | 0 | 115 из 115 |
| Ubuntu 24.04, GCC 13.3 | `asan` | 0 | 115 из 115 |
| Windows, MSVC | `windows-debug` | 0 | 52 из 52 |
| Windows, MSVC | `windows-release` | 0 | 52 из 52 |
| Windows, Clang | `windows-clang` | 0 | 52 из 52 |

Настоящий клиент на Linux, сборка `asan`. Базы `plain65` (`trade`) и `acme65` (`trade, acme`). Клиент скопирован в отдельный каталог без серверных `.so`; из библиотек платформы его программа скомпонована только с `libplatform_kernel.so`.

| Каталог модулей клиента | `plain65` | `acme65` |
|---|---|---|
| `trade` и `acme` | работает | работает, поле `acme_discount` есть |
| без `acme` | работает | «модуля acme нет в каталоге …/lib/modules» |
| `libplatform_trade.so` изменён | «модуль trade не загружен: файл … не тот, что в паспорте» | то же, и «модуль acme не загружен: нужен модуль trade» |
| каталога нет | «модуля trade нет в каталоге …» | не проверялось |

Настоящий клиент в Windows, `windows-release`, скопирован в каталог с русскими буквами в пути; сервер — на стенде, порт проброшен через `ssh`. Запись открыта, изменена и сохранена, русский текст цел. Без `trade` и с изменённой `platform_trade.dll` — те же сообщения, код 1.

В журнале сервера сообщений `asan` и `ubsan` нет.

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- Клиент под Windows теперь состоит из двух каталогов, `bin` и `lib`. Копию, сделанную по прежней инструкции в один каталог, нужно собрать заново.
- В `bin` прежних сборок Windows остались `platform_trade.dll` и `platform_sample_module.dll`. Они больше не нужны и не мешают.
- D-128 предложено, ждёт решения владельца.
