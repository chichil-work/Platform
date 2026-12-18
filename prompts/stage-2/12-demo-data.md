# Этап 2 · Подзадача 12 — Демо-данные

## Цель

Команда `platform_server add-demo-data ИМЯ` заполняет базу единицами, товарами и поступлениями. Данные описывает модуль `trade`, сервер сохраняет их обычным сохранением, поэтому у записей есть версии и журнал изменений. Несколько записей изменены по нескольку раз двумя пользователями: на этой базе в подзадаче 2.14 проверяется, что история переживает обновление модуля.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux.
- `kernel/`:
  - `Record.hpp` — запись в памяти: `Record::create(descriptor, id)`, `set`, `tablePart(name).addRow()`, `findRow`, `removeRow`, `setDeleted`, `collectChanges()` — изменения относительно версии, `acceptChanges(SaveStamp)` — после сохранения.
  - `ChangeSet.hpp` — `ChangeSet` (изменения одной записи, `baseVersion` 0 — создание) и `Commit` (пакет: `id` и `changes`, сохраняются все вместе).
  - `PlatformModule.hpp` — встроенные пользователи `kAdministratorUserId`, `kRegularUserId`.
  - `Schema::get(name)` — описание Record.
- `storage/RecordStorage.hpp` — `RecordStorage(transaction, dialect, schema)`: `load(record, id)`, `save(commit, user)` — пишет версии, автора, время и журнал; `kernel::VersionConflict`, если `baseVersion` не совпала.
- `modules/trade/`:
  - `shared/` — описания Record (`TradeModule.hpp`): `Unit` (`title`), `Product` (`title`, `unit`), `Receipt` (`date`, `comment`, табличная часть `lines`: `product`, `quantity`, `price`). Все поля, кроме `comment`, обязательные.
  - `server/` — `TradeUpdates.hpp`, библиотека `platform::trade_server`.
- `server/`: `InfobaseManager.hpp` — `Configuration` (схема и обновления модулей), `update(name, policy)`, `existing(name)`; `InstalledModules.cpp` собирает `Configuration` из модулей; `CommandLine.cpp` — команды и их вывод.
- Тесты с PostgreSQL работают, только если задана `PLATFORM_TEST_POSTGRES`. Фикстура `server/tests/InfobaseTest.hpp`. Сейчас тестов 177.

## Зависимости

Подзадача 11 этапа 2 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-045, D-046.** Журнал изменений: строка на каждое сохранение и изменённые значения. Записи сохраняются пакетом с одним автором и id пакета.
- Демо-данные — не обработчик обновления: обработчики выполняются в каждой базе, а демо-данные добавляет администратор в выбранную.
- Сервер не знает модуль `trade`: в `InfobaseManager` демо-данные приходят функцией из `Configuration`, которая строит пакеты.
- Демо-данные меняются вместе с модулем: новое обязательное поле или переименование — правка `TradeDemoData.cpp`.

## Что сделать

### 1. Storage

В `RecordStorage.hpp` — `struct AuthoredCommit { kernel::Uuid user; kernel::Commit commit; };`: пакет от имени пользователя.

### 2. Модуль trade

`modules/trade/server/include/platform/trade/TradeDemoData.hpp`, `server/src/TradeDemoData.cpp`, оба в `CMakeLists.txt`; `platform_trade_server` линкуется ещё и с `platform::trade`.

`std::vector<storage::AuthoredCommit> tradeDemoData(const kernel::Schema& schema)`. Пакеты строятся в памяти, как на клиенте: запись меняется, `collectChanges()` идёт в пакет, затем `acceptChanges({version() + 1, user, DateTime::now()})`. Так версии в пакетах совпадают с теми, что выдаст сервер. id пакета — `Uuid::generateV7()`.

id записей постоянные: `00000000-0000-7000-8000-00de0000KKNN`, `KK` — 01 единицы, 02 товары, 03 поступления, `NN` — номер. id строк — новые.

Пакеты по порядку (А — Администратор, П — Пользователь):

| № | Кто | Что |
|---|---|---|
| 1 | А | единицы `шт`, `кг`, `м` |
| 2 | А | товары: «Болт М8х40» шт, «Гайка М8» шт, «Шайба 8» шт, «Кабель ВВГ 3х2,5» м, «Краска белая» кг |
| 3 | П | поступление 1, 01.12.2026, «Метизы, счёт 145»: болт 100 × 12.50, гайка 100 × 4.20, шайба 200 × 1.10 |
| 4 | П | поступление 2, 03.12.2026, «Кабель и краска»: кабель 50 × 86.00, краска 10 × 450.00 |
| 5 | П | поступление 3, 05.12.2026: болт 20 × 12.50 |
| 6 | А | гайка переименована в «Гайка М8 оцинкованная» |
| 7 | П | поступление 1: гайки 150, строка шайбы удалена, добавлена краска 2 × 450.00 |
| 8 | А | поступление 1: цена болта 11.90, комментарий «Метизы, счёт 145, цена болта по договору» |
| 9 | А | поступление 3 помечено на удаление |

### 3. Server

- `Configuration::demoData` — `std::function<std::vector<storage::AuthoredCommit>(const kernel::Schema&)>`, по умолчанию пусто. `installedModules()` кладёт туда `trade::tradeDemoData`. Пакеты строит только `addDemoData`: ошибка в демо-данных не должна мешать запуску сервера.
- `struct DemoDataReport { bool alreadyAdded; std::vector<std::string> created; std::size_t commits; }`, `created` — по Record в порядке первого сохранения: `"trade_unit: 3"`.
- `InfobaseManager::addDemoData(name)`: нет демо-данных — `StorageError`. Одна транзакция, `lockDatabase()`. Если первая запись первого пакета уже есть (`load`) — `alreadyAdded`, база не меняется. Иначе все пакеты через `save` по порядку, затем `commit`.
- Команда `add-demo-data ИМЯ` (строка в справке): сначала `update(name, Ask)` и `printStatus`; не `Ready` — код 1. Потом:

```
demo: готова
demo: добавлены демо-данные, сохранений: 9
    trade_unit: 3
    trade_product: 5
    trade_receipt: 3
```

Повторно — `demo: демо-данные уже есть`, код 0.

## Тесты

- `InfobaseTest.hpp`: перегрузка `manager(Configuration)`.
- `CommandLineTest`, `RejectsWrongCommands`: `{"add-demo-data"}`, `{"add-demo-data", "a", "b"}`.
- `InstalledModulesTest`, новый `DemoDataHasHistoryAndIsAddedOnce`: вывод команды, строк поступлений 6, версии и пометки поступлений `3 false, 1 false, 2 true`, у поступлений после создания два разных автора, в журнале две записи о `price` строк (удалённая строка и новая цена), повтор — «уже есть» и товаров по-прежнему 5.

Тестов станет 178.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`. Новые файлы — в `CMakeLists.txt`.
- Без расширений компилятора и отключения предупреждений. Не вставляй в начало `std::vector` из структур с векторами через `insert`: GCC 13 даёт ложное `-Wnull-dereference`.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
./build/release/bin/platform_server add-demo-data demo
./build/release/bin/platform_server add-demo-data demo
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- Первый запуск печатает вывод из раздела 3, второй — «демо-данные уже есть».

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
