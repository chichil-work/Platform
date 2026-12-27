# Отчёт: этап 6, подзадача 4 «Свой набор модулей у каждой базы»

Промпт: [prompts/stage-6/04-infobase-modules.md](../../prompts/stage-6/04-infobase-modules.md). Дата: 2026-12-27.

Модули каждой базы задаёт файл `infobases/ИМЯ.conf` рядом с файлом настроек сервера. Правку применяет `update-infobase`. Клиент узнаёт набор при подключении.

## 1. Файлы

Платформа:

- `server/src/InfobaseModules.hpp`, `server/src/ConfiguredModules.{hpp,cpp}` — новые: набор модулей базы, чтение её файла и проверка зависимостей;
- `server/src/InfobaseManager`, `InstalledModules`, `Settings`, `main.cpp`, `NetworkServer`, `network/Session`, `network/Replies` — у каждой открытой базы своя схема;
- `server/src/CommandLine.cpp` — новые сообщения, команда `remove-module` убрана;
- `storage/Reorganization` — список модулей, записанных в базе; сообщение «модуль … выключен»;
- `kernel/Module` — `dependencyOrder` удалена: порядок задаёт сервер;
- `protocol/proto/platform/protocol/envelope.proto`, `Protocol.hpp` — модули и отпечаток в ответе на Handshake, версия протокола 2;
- `client/` — `SchemaOf`: схема из модулей базы, сверка отпечатка у клиента, отказ открытого рабочего места при смене набора;
- `server/tests/ConfiguredModulesTest.cpp`, `server/tests/SameModules.hpp`, `client/tests/SameSchema.hpp` — новые; остальные тесты переведены на новый конструктор;
- `README.md`, `.vscode/` — задачи работают с `~/platform-dev/server.conf`;
- `docs/admin.html` («Модули базы», «Набор модулей не собрать»), `docs/guide.html` («Настройки, один раз»), `docs/architecture.html`.

Модули (`modules/`, отдельный коммит): `trade/tests/TradeUpgradeTest.cpp` — новый конструктор `InfobaseManager`.

## 2. Команды и вывод

Сборка и тесты:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15 | `release` | 0 | 114 из 114 |
| Ubuntu 26.04, GCC 15 | `asan` | 0 | 114 из 114 |
| Ubuntu 26.04, GCC 15 | `tsan` | 0 | 38 из 38 |
| Ubuntu 24.04, GCC 13.3 | `release` | 0 | 114 из 114 |
| Ubuntu 24.04, GCC 13.3 | `asan` | 0 | 114 из 114 |
| Windows, MSVC | `windows-debug` | 0 | 51 из 51 |
| Windows, MSVC | `windows-release` | 0 | 51 из 51 |
| Windows, Clang | `windows-clang` | 0 | 51 из 51 |

Настоящие сервер и клиент, сборка `asan`, PostgreSQL 18. На сервере модули `trade` и внешний `acme`, баз две: `plain64` (`modules = trade`) и `acme64` (`modules = trade, acme`).

| Что сделано | Результат |
|---|---|
| `create-infobase` без файла | «Нет файла настроек базы …» и образец `modules = trade, acme`, код 1, база не создана |
| клиент открыл товар в обеих базах | в `acme64` поле `acme_discount` есть, в `plain64` его нет |
| клиент, собранный без `acme` | к `plain64` подключился, к `acme64` — «У клиента нет модулей этой базы: acme» |
| `acme` убран из файла, сервер работает | `update-infobase`: «занята работающим сервером», код 1 |
| сервер перезапущен | `acme64` закрыта: «нужно обновление», «модуль acme выключен»; `plain64` открыта |
| `update-infobase acme64` | «модули будут выключены: acme», код 1, база не изменена |
| то же с `--allow-data-loss` | «готова»; работающий сервер открыл базу при подключении клиента, поля `acme_discount` нет |
| `acme` возвращён в файл | таблица и поле созданы, обработчик обновления выполнен |
| файл `acme64` удалён | база готова: «файла … нет, модули прежние: platform, trade, acme» |
| `modules = acme` | закрыта: «модулю acme нужен модуль trade, а его нет в …/acme64.conf», код 1 |

В журнале сервера сообщений `asan` и `ubsan` нет. В этом сценарии данных в модуле `acme` не было. Возврат данных после выключения проверяет тест `ModuleTurnsOffAndOn`, а то, что новая версия невключённого модуля не требует обновления, — `InfobasesDifferInModules`.

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- Новой базе теперь нужен файл с модулями. Базы, созданные раньше, работают без него с прежним набором.
- Версия протокола стала 2, поэтому клиента и сервер надо пересобрать вместе.
- Задачи VS Code работают с `~/platform-dev/server.conf`. Если его нет, один раз выполните задачу `Server: create settings`. Две задачи запуска сервера объединены в одну, `Server: run`.
- D-127 принято владельцем 2026-12-27.
