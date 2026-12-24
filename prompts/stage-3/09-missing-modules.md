# Этап 3 · Подзадача 9 — База без своего модуля

## Цель

Если на сервере нет модуля, который записан в базе, сервер эту базу не открывает и не перестраивает, а называет модуль. Убрать модуль из базы насовсем можно только отдельной командой `remove-module`.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- Модули собираются вместе с сервером: `modules/*` и каталоги из опции CMake `PLATFORM_MODULE_DIRS`. Забыли опцию — сервер соберётся без внешнего модуля и не сообщит об этом.
- Реорганизация (`storage/src/Reorganization.cpp`, класс `Reorganizer`) приводит таблицы базы к `Target`: описания таблиц и список модулей сервера. Служебная таблица `platform__module` (`kModuleTable`, колонки `module`, `version`, `updated_at`) хранит модули базы. Читает её `runHandlers`, но модули, которых нет в `Target`, молча пропускает.
- Таблица принадлежит модулю по префиксу имени (`isOwned`). Поэтому свои таблицы пропавшего модуля `acme` реорганизация не трогает. Но поле `acme_discount` в `trade_product` она сочтёт лишней колонкой: с данными переименует в `acme_discount__deleted`, пустую удалит.
- `InfobaseManager::updateTables(infobase, policy, mode)` в `server/src/InfobaseManager.cpp` — общий путь для `update-infobase` (`Mode::Update`), `check` (`Mode::Check`) и `run` (`Mode::Open`). Итог — `InfobaseStatus`, его печатает `printStatus` в `server/src/CommandLine.cpp`. При `Mode::Check` и `Mode::Open` база, которую реорганизация изменила бы, получает `NeedsUpdate`, а транзакция откатывается.
- Любое исключение внутри `updateTables` становится состоянием `Failed`. Исключение из других методов `InfobaseManager` команда печатает в поток ошибок и завершается с кодом 1.
- Служебная база со списком баз реорганизуется отдельно, в `openCatalog`: её эта задача не касается.

## Зависимости

Подзадача 3.8 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-089 (принято).** База не открывается без своих модулей. `run` закрывает только эту базу и называет модуль, `update-infobase` отказывает и ничего не меняет. Убрать модуль из базы насовсем — отдельная явная команда.
- **D-050.** Лишнее с данными не удаляется, а переименовывается в `__deleted` и возвращается, если снова появилось в описании. Пустое удаляется сразу. Окончательно удаляет `purge-deleted`.
- **D-072.** Таблицы меняет только администратор явной командой.

## Что сделать

Порядок важен: сначала `storage`, затем `server`. После каждого шага проект собирается.

### Шаг 1. storage

**`storage/include/platform/storage/Reorganization.hpp`**

1. В `struct Target` добавить поле **последним**, иначе сломается инициализация `Target{{}, {}, {…}}` в тестах:

   ```cpp
   // Модули, которые реорганизация убирает из базы (D-089): их таблицы становятся лишними.
   std::vector<std::string> removedModules = {};
   ```

2. Объявить функцию рядом с `targetOf`:

   ```cpp
   // Модули, которые записаны в базе, но которых нет ни в target.modules, ни в
   // target.removedModules (D-089). По алфавиту. Базу не меняет.
   std::vector<std::string> missingModules(Transaction& transaction, const SqlDialect& dialect,
                                           const Target& target);
   ```

**`storage/src/Reorganization.cpp`**

3. `missingModules`: если `!transaction.tableExists(kModuleTable)` — вернуть пустой список (новая база). Иначе прочитать `dialect.selectRows(kModuleTable, {"module"}, {"module"})` и отобрать имена.
4. `validate`: каждое имя в `removedModules` проходит `kernel::isValidModuleName`, не повторяется и не встречается в `modules`. Иначе `StorageError`. Годится тот же `std::set modules`, что уже есть в функции.
5. `isOwned`: таблица принадлежит и модулям из `removedModules`.
6. `run()`: в список `modules`, который передаётся в `compareTables`, добавить `removedModules`.
7. `run()`, сразу после `runHandlers()`, новый метод `forgetModules()`: для каждого имени из `removedModules`, которое есть в `platform__module`, — удалить строку запросом `dialect_.deleteByKeys(kModuleTable, {"module"})` с параметром `{имя}` и добавить действие `модуль acme убран из базы`. Имени в таблице нет — ничего не делать.

Больше в реорганизации ничего менять не нужно: колонки и таблицы убирает прежний код (`removeColumn`, `removeTables`), возвращает — `restoreColumns` и `restoreTables`.

### Шаг 2. InfobaseManager

8. `enum class InfobaseState`: новое значение `MissingModules` **последним**, с комментарием: «На сервере нет модулей, которые записаны в базе (D-089). База не изменена».
9. `struct InfobaseStatus`: последним полем `std::vector<std::string> missingModules = {};` — «Только при MissingModules».
10. `updateTables` получает четвёртый параметр `const std::vector<std::string>& removedModules = {}`. После второй проверки `tryLockTables` и **до** `storage::reorganize`:

    ```cpp
    storage::Target target = storage::targetOf(configuration_.schema, configuration_.modules);
    target.removedModules = removedModules;
    status.missingModules =
        storage::missingModules(*transaction, connection.dialect(), target);
    if (!status.missingModules.empty()) {
        status.state = InfobaseState::MissingModules;
        return updated;
    }
    status.report = storage::reorganize(*transaction, connection.dialect(), target);
    ```

    Проверка одинакова для всех трёх режимов.
11. Новый публичный метод:

    ```cpp
    // Убирает из базы модули, которых нет на сервере (D-089): их таблицы и поля с данными
    // становятся удалёнными (D-050). Ask - только показать: NeedsUpdate и отчёт. Allow - выполнить.
    // StorageError, если modules - не все модули базы, которых нет на сервере, или среди них есть
    // лишние.
    InfobaseStatus removeModules(const std::string& name, const std::vector<std::string>& modules,
                                 DataLossPolicy policy);
    ```

    Порядок действий:
    1. `existing(name)`, подключиться, открыть транзакцию, получить `missing = missingModules(…)` для `Target` **без** `removedModules`. Эти проверки идут вне `updateTables`, чтобы ошибка была исключением, а не состоянием `Failed`.
    2. Для каждого имени из `modules`, которого нет в `missing`: если модуль есть в `target.modules` — `Модуль trade есть на сервере, убрать его из базы нельзя`, иначе — `В базе shop нет модуля acme`.
    3. Если в `missing` есть имена, которых нет в `modules`: `На сервере нет и других модулей базы shop: beta. Верните их на сервер или назовите в этой же команде`. Без этого вместе с `acme` пропали бы и поля `beta`.
    4. Одно имя названо дважды — считать один раз.
    5. Закрыть это подключение, затем `updateTables(infobase, policy, policy == DataLossPolicy::Ask ? Mode::Check : Mode::Update, modules).status`.
12. Комментарий у `requireKnownModuleVersions` («их таблицы обработает update-infobase») заменить: такую копию восстановить можно, но база закрыта, пока модуля нет на сервере. Поведение функции не менять.

`InfobaseRegistry` и `Session` не менять: клиент закрытой так базы получает `InfobaseUnavailable`, это уже поведение по умолчанию. Имя модуля клиенту не сообщается.

### Шаг 3. CommandLine

13. `printStatus`, новое состояние. Имена в первой строке через `, `, в команде через пробел:

    ```
    shop: закрыта, на сервере нет её модулей: acme
      База не изменена. Нужен сервер, собранный с этими модулями.
      Если они больше не нужны: platform_server remove-module shop acme
    ```

14. Коды завершения. `update-infobase` и `update-infobase --all` — 1: это уже так, код 0 только при `Ready`. `restoreInfobase`: добавить `MissingModules` в условие `usable`, код 0 — копия восстановлена. `run` — без изменений, подсказка «Обновить все закрытые базы» по-прежнему только при `NeedsUpdate`.
15. Команда `remove-module ИМЯ МОДУЛЬ [МОДУЛЬ...] [--allow-data-loss]`. Флаг — только последним. Модулей не меньше одного, ни одно имя не начинается с `--`; иначе «Неверная команда». Разбор вынести в функцию по образцу `moveOptions`. Добавить в `kHelp` после `purge-deleted`.

    Без флага, когда `removeModules` вернул `NeedsUpdate`, — показ и код 0:

    ```
    shop: модули будут убраны из базы: acme
        удалена колонка trade_product.acme_discount, данные в acme_discount__deleted
        удалена таблица acme_card, данные в acme_card__deleted
        модуль acme убран из базы
      Данные сохранятся как удалённые, окончательно их удаляет purge-deleted.
      Сделайте резервную копию и подтвердите:
        platform_server remove-module shop acme --allow-data-loss
    ```

    Строки с отступом 4 — `status.report.actions`. Если есть `status.report.losses`, после действий напечатать `  Изменятся значения:` и `printLosses`, как при `NeedsUpdate`.

    С флагом — `printStatus` и код 0 при `Ready`. Любое другое состояние, с флагом или без, — `printStatus` и код 1.

## Тесты

В `server/tests/CommandLineTest.cpp`, фикстура `InfobaseTest`. Помощники `run`, `contains`, `query`, `execute`, `addBolt`, `firstVersion` уже есть. Схема с модулем заказчика — функция в безымянном пространстве имён; `firstVersion()` — это та же схема без `acme`:

```cpp
// firstVersion() и модуль заказчика acme: свой Record и поле в чужом.
platform::kernel::Schema withAcme() {
    platform::kernel::SchemaBuilder builder;
    platform::kernel::addModule(builder, platform::kernel::PlatformModule());
    builder.addModule({"trade", {"platform"}});
    builder.addRecord("trade", {"trade_product",
                                platform::kernel::FieldSet({{"title", FieldType::text()},
                                                            {"price", FieldType::decimal(15, 2)}})});
    builder.addModule({"acme", {"trade"}});
    builder.addRecord("acme",
                      {"acme_card", platform::kernel::FieldSet({{"title", FieldType::text()}})});
    builder.extendRecord("acme", "trade_product", {{"acme_discount", FieldType::decimal(5, 2)}});
    return std::move(builder).build();
}
```

Данные: `manager(withAcme()).create(name_)`, `addBolt(name_)`, затем `UPDATE trade_product SET acme_discount = 10` и строка в `acme_card` — `INSERT` по образцу `addBolt`, колонки `id, version, deleted, created_by, created_at, updated_by, updated_at, title`.

**`MissingModuleClosesInfobase`.** Две базы: `name_` создана с `acme` и заполнена, `second = name_ + "b"` создана через `manager(firstVersion())`. Дальше работает `manager(firstVersion())`, если не сказано иное.

1. `run` с `RunEnvironment{{}, [] {}}`: код 0, в выводе `name_ + ": закрыта, на сервере нет её модулей: acme"`, `second + ": готова"` и `открыто баз: 1`. Подсказки `update-infobase --all` нет.
2. `update-infobase name_` и `update-infobase --all` — код 1; у второй команды `second` в выводе «готова».
3. `SELECT acme_discount FROM trade_product` — `10.00`, `SELECT count(*) FROM acme_card` — `1`.
4. `manager(withAcme())`, `update-infobase name_` — код 0, вывод ровно `name_ + ": готова\n"`: база не менялась.

**`RemoveModuleAsksThenKeepsDataAsDeleted`.** Одна база `name_` с `acme` и данными, сервер `manager(firstVersion())`.

1. `remove-module name_ trade` — код 1, в ошибках «есть на сервере». `remove-module name_ beta` — код 1, в ошибках «нет модуля beta».
2. `remove-module name_ acme` — код 0, в выводе действия и команда подтверждения; `acme_discount` по-прежнему `10.00`.
3. С `--allow-data-loss` — код 0, «готова». `SELECT acme_discount__deleted FROM trade_product` — `10.00`, `SELECT count(*) FROM acme_card__deleted` — `1`. `run` печатает `открыто баз: 1`.
4. `manager(withAcme())`: `update-infobase name_` — код 0, `acme_discount` снова `10.00`, в `acme_card` одна строка.

**`RejectsWrongCommands`** дополнить: `{"remove-module"}`, `{"remove-module", "a"}`, `{"remove-module", "a", "--allow-data-loss"}`, `{"remove-module", "a", "--allow-data-loss", "m"}`.

Ни один прежний тест не открывает базу с меньшим набором модулей, чем при создании. Если прежний тест упал — ошибка в новом коде: тест и проверку не ослаблять.

Было 197, станет 199. Если до начала работы `ctest` показывает другое число, взять его за исходное и написать об этом в отчёте.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- SQL — только в `storage/src/postgres/` и в обработчиках обновлений (D-059). Здесь нового SQL не нужно: хватает `selectRows` и `deleteByKeys`. В тестах SQL допустим.
- Тексты прежних состояний и устройство служебных таблиц не менять.
- Лишнего не добавлять: ни проверки версий модулей, ни загрузки `.so` — это этап 6.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте, а не решать самому.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, файлы `.proto`, `kernel/`, `client/`, `modules/`, `cmake/`, `server/src/network/`, `server/src/InfobaseRegistry.*`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний. Тесты с PostgreSQL выполнены, а не пропущены (`Skipped`): для них нужна переменная окружения `PLATFORM_TEST_POSTGRES` со строкой подключения. Если она не задана, попросить её у владельца, самому не придумывать.
- В `updateTables` вызов `missingModules` стоит раньше `reorganize`.
- Изменены только файлы: `storage/include/platform/storage/Reorganization.hpp`, `storage/src/Reorganization.cpp`, `server/src/InfobaseManager.hpp`, `server/src/InfobaseManager.cpp`, `server/src/CommandLine.cpp`, `server/tests/CommandLineTest.cpp`.

Руководство администратора (новое состояние, команда `remove-module`) обновляет архитектор вместе с приёмкой.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки, вывод `run` и `remove-module` из тестов.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало, сколько пропущено.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
