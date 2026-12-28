# Отчёт: этап 6, подзадача 10 «Каталог картотек»

Промпт: [prompts/stage-6/10-catalog.md](../../prompts/stage-6/10-catalog.md). Дата: 2026-12-28.

После входа пользователь видит, какие картотеки есть в базе, и открывает нужную по номеру. В каталоге только то, что ему разрешено читать. Перечня всех Record больше не печатает ни одна команда.

## 1. Файлы

Платформа:

- `kernel`: `RecordDescriptor::title`, `ModuleDescriptor::title`, названия модуля `platform` и его Record;
- `protocol`: сообщения `FetchCatalog` и `Catalog`, версия протокола 4;
- `server/src/List.*`, `server/src/network/Session.*`, `Replies.*`: ответ на `FetchCatalog`;
- `client/include/platform/client/Catalog.hpp`, `client/src/Catalog.cpp`: сборка каталога и поиск;
- `client/src/CatalogPages.*`: показ частями и номера; `client/src/Console.*`: команды `list`, `list ~ТЕКСТ`, номера в `list` и `new`, каталог после входа, `help` без перечня;
- `client/src/AsyncConnection.cpp`, `ServerConnection.cpp`, `Workspace.cpp`, `Requests.*`: `fetchCatalog`;
- тесты: новый `client/tests/CatalogTest.cpp`, дополнены `ConsoleClientsEditSameRecord` и `ClientRespectsRights`;
- `package/example`, `package/README.md`;
- `docs/architecture.html`, `docs/guide.html`, `docs/admin.html`.

`platform-modules`: названия в `trade/shared/src/TradeModule.cpp` и `trade/shared/src/records/*.cpp`.

## 2. Команды и вывод

Платформа:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15 | `release`, `asan` | 0 | 117 из 117 |
| Ubuntu 26.04, GCC 15 | `tsan` | 0 | 37 из 37 |
| Ubuntu 24.04, GCC 13.3 | `release`, `asan` | 0 | 117 из 117 |
| Windows, MSVC | `windows-release`, `windows-debug` | 0 | 55 из 55 |
| Windows, Clang | `windows-clang` | 0 | 55 из 55 |

Модули с пакетами из этих же сборок, вместе с `Examples.Acme`:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04 | `release`, `asan` | 0 | 5 из 5 |
| Ubuntu 24.04 | `release`, `asan` | 0 | 5 из 5 |
| Windows, MSVC | `windows-release`, `windows-debug` | 0 | 2 из 2 |

Формат чистый в обоих репозиториях.

Критерии приёмки:

| Критерий | Чем проверен |
|---|---|
| Новый пользователь видит каталог и открывает картотеку, не зная имени | Настоящие сервер и клиент на Ubuntu 26.04: каталог после входа, `list 4 title~болт` |
| Недоступного в каталоге нет, выданное право видно сразу | Там же: `user` без ролей — «Доступных вам картотек нет», с ролью — только «Товары». Без повторного входа — `ConsoleClientsEditSameRecord` и `ClientRespectsRights` |
| На экране не больше 20 картотек, нужную находит поиск | `Catalog.PrintsInParts` на 3000 картотек, `Catalog.ShowsReadableRecords` |
| Таблицы баз не меняются | Описания полей не менялись, названия в отпечаток схемы не входят |

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- Версия протокола изменилась: сервер и все клиенты обновляются вместе, прежний клиент получит «Клиент другой версии».
- Открытые заголовки `kernel` изменились: `trade`, `acme` и другие модули нужно собрать заново.
- Показ частями проверен на 3000 картотек без сервера. Базу с тысячами настоящих Record не создавали: сколько времени занимают её открытие и реорганизация, не измерено.
- Поиск не различает регистр у латиницы и русских букв. Буквы других алфавитов сравниваются как есть, «е» и «ё» — разные.
- В Windows настоящий клиент с сервером вручную не проверялся.
