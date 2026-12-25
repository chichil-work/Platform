# Отчёт: этап 5, подзадача 1 «Сборка клиента без сервера»

Промпт: [prompts/stage-5/01-client-only-build.md](../../prompts/stage-5/01-client-only-build.md). Дата: 2026-12-25.

## 1. Файлы

- `CMakeLists.txt` — опция `PLATFORM_BUILD_SERVER`; без неё не ищется libpqxx и не добавляются `storage` и `server`;
- `cmake/PlatformModules.cmake` — в `platform_add_module` только общая часть модуля, серверную добавляет новая `platform_add_server_module`;
- `modules/trade/CMakeLists.txt` — серверная часть внутри `if(PLATFORM_BUILD_SERVER)`;
- `storage/include/platform/storage/ModuleEntry.hpp`, `server/CMakeLists.txt` — комментарии;
- `README.md` — строка в таблице опций.

Код C++ не менялся.

## 2. Команды и вывод

Стенд, Ubuntu 26.04. Команды — из критериев приёмки.

| Сборка | GCC 13 | GCC 15 |
|---|---|---|
| `release` без сервера, поиск pkg-config запрещён | 69 из 69 | 69 из 69 |
| `release` | 145 из 145 | 145 из 145 |
| `asan` | 145 из 145 | 145 из 145 |

Предупреждений нет. В каталоге сборки без сервера есть `platform_client` и нет `platform_server`, `platform_client` без аргументов печатает версию и подсказку. До изменения такая же команда останавливалась на поиске libpqxx.

Отказы проверены на временной копии исходников:

| Что испорчено | Сообщение |
|---|---|
| Нет вызова `platform_add_server_module` | «Модуль trade: нет серверной части, добавьте её вызовом platform_add_server_module» |
| Остался `SERVER_TARGET` | «Модуль trade: в platform_add_module лишнее: SERVER_TARGET platform_trade_server. Серверную часть добавляет platform_add_server_module» |
| Серверная часть добавлена дважды | «Модуль trade: серверная часть добавлена дважды» |
| Цели нет | «Модуль trade: нет цели серверной части "platform_x"» |
| Модуль не добавлен | «Модуль other: сначала platform_add_module, потом platform_add_server_module» |

`tsan` не запускался: код и его настройки не менялись. На Ubuntu 24.04 и в CI не проверялось. Ветка для Windows (`WIN32`) не проверялась, это 5.2.

## 3. Тесты

Новых нет. В обычной сборке 145, без сервера 69: `kernel` 63, `protocol` 5, `modules/trade` 1. Тесты клиента пока лежат в `server/tests` и без сервера не собираются, их перенос — 5.5.

## 4. Отклонения от задания

Нет.

## 5. Проблемы и вопросы

- Модулям вне репозитория (`PLATFORM_MODULE_DIRS`) нужно перейти на два вызова. Старый вызов останавливает сборку с подсказкой.
