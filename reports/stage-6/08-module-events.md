# Отчёт: этап 6, подзадача 8 «Проверки и события модулей»

Промпт: [prompts/stage-6/08-module-events.md](../../prompts/stage-6/08-module-events.md). Дата: 2026-12-28.

Модуль проверяет записи на клиенте и на сервере, а на сервере работают события «перед записью» и «после записи». Правила пользователей и ролей — обработчики модуля `platform`.

## 1. Файлы

Платформа:

- `kernel`: `Module.hpp` (`check`), `Schema` (`check`), `SchemaBuilder` (`extendList`, `addChecks`), `Error.hpp` (`ModuleError`), `Module.cpp`;
- `storage`: новый `SaveEvents.hpp`; `ServerModule.hpp` (`beforeSave`, `afterSave`), `RecordStorage` (порядок сохранения, `StoredRecord`, `SaveOptions`), `Connection` (`limitIdleTransactions`), `SqlDialect` (`selectByText` вместо `selectUsersByLogin`), `Accounts` (без `findUsersByLogin`), `ColumnMove`;
- `server`: новые `PlatformServerModule.hpp` и `.cpp`; `InfobaseModules.hpp`, `InstalledModules.cpp`, `InfobaseManager`, `CommitChanges`, `network/Session.cpp`, `network/Replies.cpp`;
- `protocol`: `envelope.proto`, `Protocol.hpp` — снимок записи в ответе, версия протокола 3;
- `client`: `Workspace` (проверка до отправки, запись из ответа), `Requests`, `AsyncConnection`, `ServerConnection`;
- `package/example`, `package/README.md` — образец проверки и события, раздел «Проверки и события»;
- `package/PlatformConfig.cmake.in`, `package/CheckPackage.cmake` — каталог установки модулей, см. раздел 4;
- тесты: `ModuleTest`, `DynamicLibraryTest`, `RecordStorageTest`, `NetworkServerTest`, `WorkspaceTest`, `ConnectionPoolTest`, модуль `sample`, `RunningServer.hpp` (журнал сервера);
- `docs/architecture.html`, `docs/guide.html`, `docs/admin.html`.

`platform-modules`: `trade/tests/TradeUpgradeTest.cpp`, `TradeModuleTest.cpp`. Сам модуль `trade` не менялся.

## 2. Команды и вывод

Платформа:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15 | `release` | 0 | 115 из 115 |
| Ubuntu 26.04, GCC 15 | `asan` | 0 | 115 из 115 |
| Ubuntu 26.04, GCC 15 | `tsan` | 0 | 37 из 37 |
| Ubuntu 24.04, GCC 13.3 | `release` | 0 | 115 из 115 |
| Ubuntu 24.04, GCC 13.3 | `asan` | 0 | 115 из 115 |
| Windows, MSVC | `windows-debug` | 0 | 53 из 53 |
| Windows, MSVC | `windows-release` | 0 | 53 из 53 |
| Windows, Clang | `windows-clang` | 0 | 53 из 53 |

Модули с пакетами из этих же сборок:

| Где | Пресет | Предупреждений | Тесты | `check-modules` |
|---|---|---|---|---|
| Ubuntu 26.04 | `release`, `asan` | 0 | 4 из 4 | «trade 2.0.0: годен» |
| Ubuntu 24.04 | `release`, `asan` | 0 | 4 из 4 | «trade 2.0.0: годен» |
| Windows, MSVC | `windows-release`, `windows-debug` | 0 | 1 из 1 | сервера нет |

Формат чистый в обоих репозиториях.

Критерии приёмки:

| Критерий | Чем проверен |
|---|---|
| Ошибка обработчика отменяет один пакет, в журнале — модуль и причина | `ModuleChecksAndCompletesRecords`, `HandlersTakePartInSave` |
| Простоявший дольше срока обработчик не держит блокировки | `HandlersTakePartInSave`, срок в тесте — 100 мс: подключение закрыл PostgreSQL |
| Прежние правила пользователей и ролей | `ClientRespectsRights`, через настоящий Commit |
| Клиент находит ошибку без связи, сервер — сам | `ModuleChecksAndCompletesRecords` |
| Запись на клиенте после сохранения такая же, как в базе | `ModuleChecksAndCompletesRecords` |

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- Исправлена ошибка пакета, найденная владельцем: если первая настройка модулей не находила платформу, `cmake --install` и потом ставил их в `/usr/local`, а не к платформе. Теперь каталог по умолчанию заменяется при любой настройке. Этот случай добавлен в тест `Package.BuildsModule`; после правки повторены `release` и `asan` на обеих Ubuntu, `windows-debug` и `windows-release`.
- Схема теперь хранит ссылки на модули, из которых собрана, поэтому они должны жить дольше неё. Модули сервера и клиента живут до конца программы, а тесты `trade` пришлось поправить.
- Изменились открытые заголовки, а с ними ключ сборки: все модули нужно собрать заново. Клиент и сервер прежней сборки с новыми не работают: версия протокола другая.
- Обработчик, который завис совсем и не возвращается, занимает поток сервера до перезапуска. Блокировки в базе при этом освобождаются. Остановить чужой код C++ сервер не умеет (D-119).
- Проверка в общей части (`check`), которая зависла на сервере, тоже отключается через 30 секунд, но имени модуля в журнале не будет: видна только ошибка PostgreSQL.
- `findByText` просматривает всю таблицу. Для пользователей и небольших справочников этого хватает, для больших понадобится индекс.
