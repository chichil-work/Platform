# Отчёт исполнителя: этап 3, подзадача 9 «База без своего модуля»

Промпт: [prompts/stage-3/09-missing-modules.md](../../prompts/stage-3/09-missing-modules.md). Дата: 2026-12-23.

## 1. Файлы

Изменены файлы из критериев приёмки:

- `storage/include/platform/storage/Reorganization.hpp`: `Target::removedModules`, `missingModules()`;
- `storage/src/Reorganization.cpp`: `missingModules()`, проверка в `validate`, `isOwned`, `forgetModules()`;
- `server/src/InfobaseManager.hpp`: состояние `MissingModules`, `InfobaseStatus::missingModules`,
  `removeModules()`, четвёртый параметр `updateTables`;
- `server/src/InfobaseManager.cpp`: `removeModules()`, проверка в `updateTables` раньше `reorganize`,
  новый комментарий у `requireKnownModuleVersions`;
- `server/src/CommandLine.cpp`: вывод состояния, команда `remove-module`, справка, код 0 у
  `restore-infobase` при `MissingModules`;
- `server/tests/CommandLineTest.cpp`: два теста и четыре неверные команды.

Новый файл один — этот отчёт (по просьбе владельца).

## 2. Команды и вывод

Ничего не собиралось и не запускалось: в среде исполнителя нет компилятора и CMake. Формат
`clang-format` не проверен.

Ожидаемый по коду вывод `run` (не фактический):

```text
<база>: закрыта, на сервере нет её модулей: acme
  База не изменена. Нужен сервер, собранный с этими модулями.
  Если они больше не нужны: platform_server remove-module <база> acme
```

Ожидаемый по коду вывод `remove-module` без флага (не фактический):

```text
<база>: модули будут убраны из базы: acme
    удалена колонка trade_product.acme_discount, данные в acme_discount__deleted
    удалена таблица acme_card, данные в acme_card__deleted
    модуль acme убран из базы
  Данные сохранятся как удалённые, окончательно их удаляет purge-deleted.
  Сделайте резервную копию и подтвердите:
    platform_server remove-module <база> acme --allow-data-loss
```

Результат проверки владельцем: пока нет.

## 3. Тесты

- `MissingModuleClosesInfobase`: `run` закрывает только базу без модуля; `update-infobase` и `--all`
  дают код 1 и ничего не меняют; с вернувшимся модулем база «готова» без действий.
- `RemoveModuleAsksThenKeepsDataAsDeleted`: отказ для модуля, который есть на сервере, и для
  неизвестного; показ без изменений; выполнение с `--allow-data-loss`; возврат данных вместе с модулем.
- `RejectsWrongCommands`: четыре неверные формы `remove-module`.

Было 197 (из промпта, исходное число не измерялось), должно стать 199: по тексту найдено 199
объявлений `TEST`. Число пропущенных неизвестно.

## 4. Отклонения от задания

Мелкие:

- из `removeModules` в `updateTables` передаётся `missing`, а не `modules`: после проверок это то же
  множество, но без повторов;
- повторы имён убираются и при разборе команды, чтобы показ и команда подтверждения не печатали имя
  дважды;
- имя базы в `remove-module` тоже не может начинаться с `--`.

## 5. Проблемы и вопросы

Вопросов нет, расхождений промпта с кодом не найдено.

Не покрыто тестами (промпт этого не требовал):

- отказ, когда названы не все отсутствующие модули («На сервере нет и других модулей базы…»);
- код 0 у `restore-infobase` при `MissingModules`;
- блок «Изменятся значения» в показе `remove-module`;
- повтор имени модуля в команде.

Архитектору:

- `docs/admin.html` не менялся. Туда нужны новое состояние, команда `remove-module` и код возврата
  `restore-infobase`.
- Статус 3.9 в `docs/architecture.html` тоже за архитектором.
- Отчёты исполнителя владелец предложил хранить в репозитории: `reports/stage-N/NN-name.md`. Если
  подходит, стоит записать это в `prompts/README.md`.
