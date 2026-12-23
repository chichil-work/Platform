# Этап 3 · Подзадача 9 — База без своего модуля

## Цель

Если на сервере нет модуля, который записан в базе, сервер эту базу не открывает и не перестраивает, а называет модуль. Убрать модуль из базы насовсем можно только отдельной командой `remove-module`.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- Модули собираются вместе с сервером: `modules/*` и каталоги из опции CMake `PLATFORM_MODULE_DIRS`. Забыли опцию — сервер соберётся без внешнего модуля и не сообщит об этом.
- Реорганизация (`storage/src/Reorganization.cpp`) приводит таблицы базы к `Target`: описания таблиц и список модулей сервера. Служебная таблица `platform__module` (`kModuleTable`, колонки `module`, `version`, `updated_at`) хранит модули базы. Читает её `runHandlers`, но модули, которых нет в `Target`, пропускает.
- Таблица принадлежит модулю по префиксу имени (`isOwned`). Поэтому свои таблицы пропавшего модуля `acme` реорганизация не трогает. Но поле `acme_discount` в `trade_product` она сочтёт лишней колонкой: с данными переименует в `acme_discount__deleted`, пустую удалит. То же с табличной частью `acme` в чужом Record.
- `InfobaseManager::updateTables(infobase, policy, mode)` — общий путь для `update-infobase` (`Mode::Update`), `check` (`Mode::Check`) и `run` (`Mode::Open`). Итог — `InfobaseStatus`, его печатает `printStatus` в `server/src/CommandLine.cpp`.
- Служебная база со списком баз реорганизуется отдельно, в `openCatalog`: её эта задача не касается.
- `requireKnownModuleVersions` пропускает копию с модулем, которого у сервера нет: базу можно восстановить. Так и остаётся.

## Зависимости

Подзадача 3.8 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-089 (принято).** База не открывается без своих модулей. `run` закрывает только эту базу и называет модуль, `update-infobase` отказывает и ничего не меняет. Убрать модуль из базы насовсем — отдельная явная команда.
- **D-050.** Лишнее с данными не удаляется, а переименовывается в `__deleted` и возвращается, если снова появилось в описании. Окончательно удаляет `purge-deleted`.
- **D-072.** Таблицы меняет только администратор явной командой.

## Что сделать

### storage

1. `Reorganization.hpp`: в `Target` последним полем `std::vector<std::string> removedModules = {};` — модули, которые реорганизация убирает из базы.
2. `std::vector<std::string> missingModules(Transaction&, const SqlDialect&, const Target&)` — модули из `platform__module`, которых нет ни в `target.modules`, ни в `target.removedModules`, по алфавиту. Таблицы `platform__module` нет — пусто. Базу не меняет.
3. `Reorganization.cpp`:
   - `validate`: имя в `removedModules` верное, не повторяется и не встречается в `modules`; иначе `StorageError`;
   - `isOwned` и список модулей для `compareTables` учитывают `removedModules`: таблицы убранного модуля становятся лишними и уходят по правилам D-050;
   - после обработчиков обновления строка каждого убранного модуля удаляется из `platform__module` (`deleteByKeys`), в отчёт — действие `модуль acme убран из базы`. Строки нет — действия тоже нет.

   Если модуль позже вернётся, его строки в базе не будет: обработчики обновления выполнятся с начала. Они и так обязаны выдерживать повторный запуск.

### server

4. `InfobaseManager.hpp`: состояние `InfobaseState::MissingModules` и поле `InfobaseStatus::missingModules` (заполнено только при нём).
5. `updateTables`: сразу после блокировки таблиц и до `reorganize` вызвать `missingModules`. Не пусто — состояние `MissingModules`, транзакция не фиксируется. Действует во всех трёх режимах.
6. `InfobaseManager::removeModules(name, modules, policy)` возвращает `InfobaseStatus`. Сначала проверка, `StorageError`:
   - модуля нет в `platform__module` этой базы — `В базе shop нет модуля acme`;
   - модуль есть у сервера — `Модуль trade есть на сервере, убрать его из базы нельзя`;
   - на сервере нет ещё каких-то модулей базы, а в команде они не названы — перечислить их. Иначе реорганизация убрала бы и их поля.

   Затем `updateTables` с `removedModules`: `Ask` — `Mode::Check`, `Allow` — `Mode::Update` с разрешённой потерей. Остальные расхождения таблиц с кодом исправятся той же реорганизацией: показ перечисляет и их.
7. `CommandLine.cpp`, `printStatus` для нового состояния:

   ```
   shop: закрыта, на сервере нет её модулей: acme
     База не изменена. Нужен сервер, собранный с этими модулями.
     Если они больше не нужны: platform_server remove-module shop acme
   ```

   Подсказка `run` «Обновить все закрытые базы» по-прежнему появляется только при `NeedsUpdate`. `update-infobase` и `update-infobase --all` завершаются с кодом 1, остальные базы при `--all` обновляются. `restore-infobase` завершается с кодом 0, как при «нужно обновление»: копия восстановлена.
8. Команда `remove-module ИМЯ МОДУЛЬ [МОДУЛЬ...] [--allow-data-loss]`, флаг — только последним. Без флага — показ, код 0:

   ```
   shop: модули будут убраны из базы: acme
       удалена колонка trade_product.acme_discount, данные в acme_discount__deleted
       модуль acme убран из базы
     Данные сохранятся как удалённые, окончательно их удаляет purge-deleted.
     Сделайте резервную копию и подтвердите:
       platform_server remove-module shop acme --allow-data-loss
   ```

   Если реорганизация заодно изменит значения (`report.losses`), показать их, как при «нужно обновление». С флагом — `printStatus` и код 0 при `Ready`. Другие состояния (`Busy`, `Failed`, `TablesDiffer`) в обоих случаях — `printStatus` и код 1. Добавить команду в справку.
9. `InfobaseRegistry`: клиент закрытой так базы получает `InfobaseUnavailable`, как сейчас для прочих состояний. Протокол не меняется, имя модуля клиенту не сообщается.
10. Комментарий у `requireKnownModuleVersions` («их таблицы обработает update-infobase») исправить: такая база закрыта, пока модуля нет.

## Тесты

В `server/tests/CommandLineTest.cpp`, фикстура `InfobaseTest`. Схема: `platform`, `trade` с `trade_product` и `acme` (зависит от `trade`) со своим Record `acme_card` и полем `acme_discount` в `trade_product`. База создана с тремя модулями, в товаре скидка заполнена, в `acme_card` есть строка.

- `MissingModuleClosesInfobase`: сервер без `acme`. `run` — «на сервере нет её модулей: acme», открыто баз: 0. `update-infobase` — код 1, `update-infobase --all` обновляет вторую базу, в которой `acme` нет. Колонка `acme_discount` и таблица `acme_card` на месте. Сервер с `acme` снова открывает базу без обновления.
- `RemoveModuleAsksThenKeepsDataAsDeleted`: `trade` и неизвестный модуль — ошибка; показ базу не меняет; с флагом база готова, есть `acme_discount__deleted` и `acme_card__deleted`, `run` её открывает. После `update-infobase` сервером с `acme` скидка и строка `acme_card` вернулись.

`RejectsWrongCommands` дополнить: `remove-module` без аргументов, с одним, с флагом вместо модуля. Если прежний тест открывал базу с меньшим набором модулей, чем при создании, дать ему те же модули, а не ослаблять проверку.

Было 197, станет 199.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- SQL — только в `storage/src/postgres/` и в обработчиках обновлений (D-059): хватает готовых `selectRows`, `deleteByKeys`.
- Тексты прежних состояний не менять. Устройство служебных таблиц не менять.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, файлы `.proto`, `kernel/`, `client/`, `cmake/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- `updateTables` не вызывает `reorganize`, пока в базе есть модуль, которого нет ни у сервера, ни в `removedModules`.

Руководство администратора (новое состояние, команда `remove-module`) обновляет архитектор вместе с приёмкой.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки, вывод `run` и `remove-module` из тестов.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
