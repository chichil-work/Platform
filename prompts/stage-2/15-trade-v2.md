# Этап 2 · Подзадача 15 — Сквозной сценарий: модуль trade версии 2

## Цель

Выходит версия 2 модуля `trade`: справочник складов, обязательный склад в поступлении, цена строки поступления переименована `price` → `purchase_price`. База версии 1 с данными и историей открывается версией 2, затем снова версией 1 и снова версией 2 — данные и история на месте. Подзадача закрывает этап 2.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux.
- Модуль `trade` (D-055, D-056): каждый Record — пара `modules/trade/shared/include/platform/trade/records/<Имя>.hpp` и `shared/src/records/<Имя>.cpp` со `struct <Имя>` (ключи полей) и `describe()`. Список Record модуля собирает CMake. Версия модуля и обработчики — `server/src/TradeUpdates.cpp`, демо-данные — `server/src/TradeDemoData.cpp`.
- `kernel::FieldDescriptor { name; type; required; module; previousNames; }`: `previousNames` — прежние имена (D-051).
- Реорганизация (`storage/Reorganization.cpp`) уже умеет всё, что нужно сценарию: переименование по подсказке в обе стороны с переименованием в журнале изменений, мягкое удаление таблицы и колонки-ссылки и их возврат, понижение версии модуля.
- Колонки полей в базе необязательные: `required` проверяет только сохранение (D-043); смена одной пометки удаления не проверяется (D-047).
- Тесты с PostgreSQL работают, только если задана `PLATFORM_TEST_POSTGRES`. Фикстура `server/tests/InfobaseTest.hpp`. Сейчас тестов 179.

## Зависимости

Подзадачи 2.12–2.14 выполнены и закоммичены.

## Решения, под которые написана задача

- **D-049.** Повысили версию модуля или понизили — разницы нет. Обработчиков у версии 2 нет: старые поступления остаются без склада, его заполняют при следующем изменении.
- **D-050, D-051, D-053.** Прежнее имя `price` не удаляется из описания, пока есть базы версии 1.
- Описание версии 1 для теста замораживается в самом тесте: тест проверяет переход с выпущенной версии, а не с той, что получится из текущих файлов.

## Что сделать

### 1. Модуль trade

- `records/Warehouse.hpp`, `.cpp`: `trade_warehouse`, `title` — `string(100)`, обязательное. Совпадает с примером из `guide.html#full-cycle`.
- `Receipt`: после `comment` — `warehouse`, ссылка на `trade_warehouse`, обязательное (`kWarehouse`). В строке `Line::kPrice` → `Line::kPurchasePrice{"purchase_price"}`, в описании `previousNames {"price"}`.
- `TradeUpdates.cpp`: версия 2, без обработчиков.
- `TradeDemoData.cpp`: склады `04` — «Основной склад», «Магазин» в первом пакете вместе с единицами; поступления 1 и 2 — основной склад, 3 — магазин; `kPurchasePrice`. Пакетов по-прежнему 9.

### 2. Тесты

- `TradeModuleTest::KeysMatchDescriptions`: склад и `kPurchasePrice`.
- `DemoDataHasHistoryAndIsAddedOnce`: строка `trade_warehouse: 2` после единиц, в журнале — `purchase_price`.
- `ReleasedFormatStays`: в `releasedHints` — `{"trade_receipt__lines", "price", "purchase_price"}`.
- Новый `server/tests/TradeUpgradeTest.cpp` (в `CMakeLists.txt`), тест `TradeUpgradeAndRollbackKeepDataAndHistory`:
  - `TradeVersion1` — `kernel::Module` с описанием trade версии 1 (единица `string(50)`, товар `string(200)` и ссылка на единицу, поступление с `date`, `comment` и строками `product`, `quantity decimal(15, 3)`, `price decimal(15, 2)`), конфигурация с версией 1;
  - версия 1: единица, товар, поступление со строкой 12.50, затем цена 11.90 — обычным сохранением;
  - версия 2: цены по версиям через `loadVersion` — `12.50, 11.90`; изменение старого поступления без склада — `ValidationFailed`; со складом сохраняется;
  - версия 1: `12.50, 11.90, 11.90`, `warehouse__deleted` заполнен; версия 1 меняет цену на 11.50;
  - версия 2: `12.50, 11.90, 11.90, 11.50`, склад поступления — «Основной склад», в журнале строк только `purchase_price`, `platform__deleted` пуст.

Тестов станет 180.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`. Новые файлы — в `CMakeLists.txt`, кроме папок `records` (D-056).
- Без расширений компилятора и отключения предупреждений.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
