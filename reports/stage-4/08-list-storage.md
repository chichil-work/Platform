# Отчёт: этап 4, подзадача 8 «Список: хранилище»

Промпт: [prompts/stage-4/08-list-storage.md](../../prompts/stage-4/08-list-storage.md). Дата: 2026-12-25.

## 1. Файлы

Созданы:

- `kernel/include/platform/kernel/RecordList.hpp` — условия, сортировка, размер части;
- `storage/include/platform/storage/RecordList.hpp`, `storage/src/RecordList.cpp` — `readList`: проверка запроса, права, чтение части;
- `storage/tests/RecordListTest.cpp`.

Изменены:

- `kernel/`: описание Record (`sortable`, `listFields`, `presentation`), их проверка в `SchemaBuilder`, признак `sortable` в отпечатке схемы;
- описания `platform_user`, `platform_role`, `trade_unit`, `trade_warehouse`, `trade_product`, `trade_receipt`;
- `storage/`: индекс списка в описании таблицы, его создание, удаление и переименование при реорганизации, запрос части в диалекте PostgreSQL;
- `server/`: признак индекса в файле резервной копии (`backup.proto`, `BackupFile.cpp`).

## 2. Команды и вывод

Стенд, Ubuntu 26.04, PostgreSQL 18.

| Пресет | После кода 4.8 | После пересмотра тестов |
|---|---|---|
| `release` | 152 из 152 | 142 из 142 |
| `asan` | 152 из 152 | 142 из 142 |
| `tsan` (только тесты с потоками) | 39 из 39 | 35 из 35 |

Числа одинаковы для GCC 13 и GCC 15. Предупреждений компилятора нет, формат проверен. Пресет `debug`, Ubuntu 24.04 с libpqxx 7.8 и CI не проверялись.

Команды и сценарии руководства разработчика выполнены на стенде: база, пароли, один клиент, копия и восстановление, удаление базы, полный цикл со справочником поставщиков. Вывод совпал с описанием. Сценарий с двумя клиентами проверяет только автоматический тест.

## 3. Тесты

Было 149, с 4.8 стало 152, после пересмотра — 142.

Новые:

| Тест | Что проверяет |
|---|---|
| `RecordListTest.PagesKeepOrderBothWays` | Части без пропусков и повторов в обе стороны, одинаковые и пустые значения, порядок по умолчанию, план запроса использует индекс |
| `RecordListTest.AppliesConditionsAndRights` | Условия, права на Record и на Record ссылки, отказы на неверный запрос |
| `SchemaBuilder.ChecksLists` | Проверка `sortable`, `listFields`, `presentation` |

Дополнены: `ProtocolTest`, `PostgresDialectTest`, `TableDefinitionTest`, `ReorganizationTest`, `RestoreInfobaseCreatesAndReplaces`.

Устаревших тестов при пересмотре не нашлось. Объединены те, что проверяли одно правило или повторяли подготовку базы (D-098), проверки сохранены:

| Стало | Было |
|---|---|
| `InfobaseTest.DeletedColumnMovesThenPurges` | `MoveColumnAsksSavesAndOverwrites`, `PurgeDeletedAsksThenDeletes` |
| `InfobaseTest.MissingModuleClosesInfobase` | он же и `RemoveModuleAsksThenKeepsDataAsDeleted` |
| `InfobaseTest.RunWaitsForUpdateThenHoldsInfobase` | `RunWaitsForExplicitUpdate`, `RunHoldsInfobasesUntilStopped` |
| `InfobaseTest.CommandsCreateAndListInfobases` | он же и `FailedInfobaseDoesNotStopOthers` |
| `RecordStorageTest.SimultaneousSavesDoNotMix` | `OnlyOneOfSimultaneousSavesWins`, `ReferenceDoesNotBlockSavingTarget` |
| `RejectsInvalidValues` у `Date`, `DateTime`, `Decimal` | `RejectsInvalidText` и проверка конструктора |
| `FieldType.FactoriesCheckAndSetProperties` | `FactoriesSetProperties`, `FactoriesRejectInvalidParameters` |
| `SchemaBuilder.ChecksTableNames` | `ChecksRecordName`, `LimitsTablePartTableName` |

`StartWarnsAboutDataLossAndWaits` переименован в `TypeChangeWaitsForConfirmation`: таблицы давно меняет не запуск сервера. `LongNamesDoNotClash` проверяет имена без PostgreSQL и теперь заодно индексы списков.

## 4. Замер

100 000 товаров, `release`, GCC 15, PostgreSQL 18 с базой в памяти. Медиана из 15 запросов.

| Запрос | Время, мс |
|---|---|
| Первая часть, 50 строк, без указаний | 0,74 |
| Первая часть, 500 строк | 3,98 |
| Часть после 85 000 строк, 50 строк | 0,84 |
| По названию: первая часть | 0,80 |
| По названию: часть после 85 000 строк | 0,93 |
| Условие по единице, подходит 10% товаров | 0,80 |
| «Содержит», подходит 0,7% товаров | 9,79 |
| «Содержит», не подходит ничего | 135 |
| Весь список частями по 500 | 741 |

Место: таблица 17 МБ, индекс по дате создания 4 МБ, по названию 11 МБ. Вставка 100 000 строк с двумя индексами дольше на 19%: 4,9 секунды вместо 4,1.

База в памяти, поэтому на обычном диске первое чтение будет медленнее. Порядок величин между запросами останется.

## 5. Отклонения от задания

Нет.

## 6. Проблемы и вопросы

- «Содержит» читает всю таблицу. На 100 000 записей это 0,14 секунды; если таблицы станут в десятки раз больше, понадобится отдельный индекс PostgreSQL для поиска внутри строк.
- Длинный текст приходит в список целиком. В 4.9 решить, обрезать ли его.
- Модуль заказчика не может добавить своё поле в список чужого Record: `listFields` задаёт только тот модуль, которому Record принадлежит.
- После обновления сервера каждой базе нужен `update-infobase`: он строит индексы. Отпечаток схемы изменился, поэтому клиент нужен из той же сборки.
