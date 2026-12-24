# Этап 4 · Подзадача 0 — Слияние тестов

> Написан под предложенное решение D-098. Пока владелец его не принял, промпт не выполнять.

## Цель

Тестов становится 134 вместо 199. Ни одна проверка не теряется: семь тестов удаляются, потому что их проверяют другие, остальные объединяются. Рабочий код не меняется.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13. Тесты — GoogleTest.
- Сейчас 199 тестов: 57 создают базу PostgreSQL, 142 быстрые. Станет 49 и 85.
- Тесты лежат в `kernel/tests`, `protocol/tests`, `storage/tests`, `modules/trade/tests`, `server/tests`, по файлу на тему.

## Зависимости

Этап 3 завершён, код закоммичен. Выполняется до подзадачи 4.1.

## Решения, под которые написана задача

- D-098 (предложено) — тесты, которые проверяют одно правило с разных сторон, объединяются, в том числе быстрые. Части отделяет `SCOPED_TRACE`.
- D-060 — тест, который полностью перекрыт другим, удаляется.

## Что сделать

### Как объединять

1. Проверки переносить дословно: ни одного `EXPECT_`, `ASSERT_`, `expectError` и ни одного примера из списков не выбросить и не ослабить. Исключение — только то, что ниже названо удаляемым.
2. Каждая бывшая часть — свой блок `{ SCOPED_TRACE("о чём часть"); … }` со своими данными. Образец — `RecordStorageTest.ChecksVersions`. Если часть — одна-две строки без своих данных, блок не нужен.
3. `ASSERT_` завершает весь тест. Поэтому он нужен только там, где без него дальше нельзя, как и сейчас.
4. Объединённый тест стоит на месте первого из исходных. Комментарии исходных тестов переносятся к своим частям.
5. После слияния убрать `#include`, `using` и функции, которые больше не нужны.

### Удалить: их проверяют другие тесты

| Тест | Где это проверяется |
|---|---|
| `PlatformModule.DescribesUsers` | Пересказывает описание модуля. Пользователей с логином и без него сохраняет `RecordStorageTest` |
| `RecordDescriptor.FindsTablePart` | `Schema.BuildsBaseModuleAlone`. Перенести туда одну проверку: `findTablePart("services")` у `trade_receipt` возвращает `nullptr` |
| `Record.CopyIsIndependent` | `ChangeSet.ServerGetsSameStateAsClient`: изменена копия записи, а исходная принимает изменения, только если сама не изменена |
| `RecordCodec.ClientChangesReachServer` | Объединённый `ChangeSet.ServerGetsSameStateAsClient`, `RecordCodec.RoundTrip`, по сети — `ClientRespectsRights` и `ConsoleClientsEditSameRecord` |
| `RecordCodec.OneChangedFieldIsSmallerThanSnapshot` | Что уходят только изменённые поля, проверяет `ChangeSet.ContainsOnlyChanges` |
| `PostgresDialect.BuildsRecordQueries` | Повторяет текст SQL из кода. Сами запросы выполняет каждый `RecordStorageTest`, блокировку — `ReferenceDoesNotBlockSavingTarget` |
| `InfobaseTest.UpdatesTablesOnStart` | Переименование с данными — `TradeUpgradeAndRollbackKeepDataAndHistory` и `ReorganizationTest`, `update-infobase --all` — `RunWaitsForExplicitUpdate` |

### Объединить: `kernel`

| Файл | Новый тест | Из чего |
|---|---|---|
| `ChangeSetTest` | `ContainsOnlyChanges` | `ContainsOnlyChangedFields`, `UnchangedRecordGivesNothing`, `DeletionAndRestoreSendOnlyTheMark` |
| | `DescribesRowChanges` | он же, `RowFieldChangeHasNoOrder`, `MovedRowHasOnlyOrder` |
| | `ServerGetsSameStateAsClient` | он же, `AllRowsCanBeRemoved`, `NewRecordContainsAllFilledFieldsAndRows`, `ServerCreatesNewRecord` |
| | `RejectsChangesForAnotherState` | `SecondClientGetsVersionConflict`, `RecordWithOwnChangesRejectsOthers` |
| `DateTest` | `ParsesItsOwnText` | он же, `DefaultIsUnixEpoch` |
| | `ComparesAndAddsDays` | `Compares`, `AddsDaysThroughSysDays` |
| `DateTimeTest` | `ParsesItsOwnText` | он же, `DefaultIsUnixEpoch`, `ParsesFractionOfAnyLength`, `TimeBeforeEpochIsNegative` |
| `DecimalTest` | `ParsesItsOwnText` | он же, `DefaultIsZero`, `ParseNormalizesMinusZeroAndLeadingZeros`, `KeepsScaleInText` |
| | `AddsAndSubtracts` | он же, `ArithmeticOverflowThrows` |
| | `Rounds` | `RoundsHalfAwayFromZero`, `RoundingToLargerScaleAddsZeros` |
| `UuidTest` | `ParsesItsOwnText` | он же, `DefaultIsNil`, `ParsesUpperCase` |
| | `GeneratesIncreasingVersion7` | `GeneratedHasVersionVariantAndCurrentTime`, `GeneratedValuesStrictlyIncrease` |
| `FieldTypeTest` | `FactoriesSetProperties` | он же, `ComparesWithParameters` |
| | `AcceptsOnlyItsOwnValueType` | он же, `Value.DefaultIsNull`, `NullFitsAnyType`, `RejectsNilReference` |
| | `ChecksStrings` | `CountsStringLengthInCharacters`, `RejectsInvalidUtf8AndZeroByte` |
| `RecordDescriptorTest` | `Names.ChecksNames` | `AcceptsValidNames`, `RejectsInvalidNames` |
| | `FieldSet.KeepsOrderAndFindsFields` | он же, `UnknownFieldIsNotFound` |
| `RecordTest` | `NewRecordIsEmpty` | он же, `CreateUsesGivenId`, `SnapshotKeepsOnlyFilledFieldsAndParts` |
| | `RestoredValueIsNotAModification` | он же, `DeletionMarkIsAModification` |
| | `AuditFollowsSaves` | он же, `SaveRequiresUser` |
| `SchemaTest` | `Schema.BuildsBaseModuleAlone` | он же, `FindsRecordsByName`, `DescriptorOutlivesSchema` |
| | `Schema.CustomerModuleExtendsBase` | он же, `SchemaBuilder.ExtendsThroughIntermediateDependency` |
| | `SchemaBuilder.LimitsForeignRecords` | `ForeignRecordRequiresPrefix`, `ForeignRecordRequiresDependency`, `ForeignTablePartRequiresDependencyOnItsOwner`, `ForeignFieldsCannotBeRequired` |
| | `SchemaBuilder.RejectsUnknownTargetsAndDuplicates` | он же, `RejectsUnknownModule` |
| `TablePartTest` | `MovesAndRemovesRows` | `MovesRows`, `RemovesRows` |
| | `RevertedRowChangesAreNotAModification` | `AddedAndRemovedRowIsNotAModification`, `RowReturnedWithSameIdKeepsOriginalValues`, `RowFieldChangeModifiesRecord` |

`PlatformModule.BuiltinUserIdsAreFixed` и `CustomerModuleExtendsUsers` остаются: первый бережёт выпущенные id, второй один проверяет вызов `Module::extend()`.

### Объединить: `protocol`

| Файл | Новый тест | Из чего |
|---|---|---|
| `RecordCodecTest` | `RoundTrip` | `SnapshotRoundTrip`, `ChangeSetRoundTrip`, `KeepsDifferenceBetweenMissingAndEmpty` и снимок без автора из `HandlesAudit` |
| | `RejectsInvalidMessages` | он же и испорченный автор из `HandlesAudit` |

### Объединить: `storage`

| Файл | Новый тест | Из чего |
|---|---|---|
| `DatabaseServerTest` | `DatabaseServer.ReportsWrongAddress` | `RejectsUriAddress`, `ReportsUnavailableServer` |
| | `DatabaseTest.CreatesConnectsAndDropsOnce` | он же, `ReportsVersion` |
| | `DatabaseTest.ConnectionIsUtf8UtcAndTransactional` | `UsesUtf8AndUtc`, `FailedStatementRollsBackPreviousOnes` — на одной временной базе |
| `CompareTablesTest` | `CompareTables.FindsNothingInSameTables` | он же, `IgnoresColumnOrder` |
| `TableDefinitionTest` | `DescribesRecordsAndTableParts` | `EveryRecordAndTablePartHasTable`, `RecordHasServiceColumnsFirst`, `TablePartBelongsToRecord` |
| `RecordStorageTest` | `UpdatesOnlyChangesAndKeepsHistory` | `UpdatesOnlyChangesAndAudit`, `HistoryKeepsEveryChange` |
| | `OnlyOneOfSimultaneousSavesWins` | он же, `OnlyOneOfSimultaneousLoginsWins` |
| | `CommitSavesAllOrNothing` | он же, `RejectsBrokenReferencesAndUnknownUsers` |

В блоке логинов порядок объявлений сохранить: `second` объявлен раньше транзакции, об этом есть комментарий.

Не переименовывать `DatabaseTest.DatabaseProtectsReferences`, `ReorganizationTest.RenamesByHintsBothWays` и `RecordStorageTest.SavesTablePartRowsAndOrder` и ничего в них не добавлять: по ним построена инструкция владельца.

### Объединить: `server`

1. **`CommandLine.WorksWithoutDatabase`** — из `PrintsHelpWithoutDatabase`, `RejectsWrongCommands`, `ReportsUnavailableDatabase`. Из списка неверных команд убрать `{"draft-migration"}`: такой команды давно нет, неизвестную проверяет `{"unknown"}`.
2. **`InfobaseTest.CommandsCreateAndListInfobases`** — он же и `CreatesSeveralInfobasesWithTables` из `InfobaseManagerTest.cpp`. Остаётся в `CommandLineTest.cpp`, везде `manager(firstVersion())`:
   - `update-infobase --all` без баз — «Информационных баз нет»;
   - `create-infobase name_ + "b" --locale en-US`, затем `create-infobase name_` — код 0;
   - `list-infobases` печатает ровно `name_ (ru-RU)` и `name_b (en-US)`, каждую с новой строки;
   - `datlocprovider` базы `name_` — `i`, таблица `trade_product` пуста в обеих базах;
   - `update-infobase --all` печатает «готова» для обеих;
   - повторное `create-infobase name_` — код 1.
3. **`InfobaseTest.ClientRespectsRights`** — он же и `NotifyRespectsRights`:
   - сразу после входа `user` подписывается на `trade_product`. После первого сохранения товара администратором `user.waitForChanges(200ms)` пуст;
   - после выдачи роли с правом чтения администратор сохраняет ещё один, новый товар. `user` за 10 секунд получает ровно одно изменение: этот товар, версия 1;
   - в самом конце у пользователя убирают строку роли, администратор меняет этот второй товар, и `waitForChanges(200ms)` снова пуст. Строку запомнить при выдаче: `id()` строки, которую вернул `addRow()`;
   - все прежние проверки обоих тестов на месте. Упоминания D-066, D-080 и D-085 — в комментарии к тесту.
4. В `CommandLineTest.cpp` комментарий «Смена типа: "12.50" в строку из трёх символов не помещается.» стоит не у своего теста. Перенести его к `StartWarnsAboutDataLossAndWaits`.

Остальные тесты сервера не трогать: у каждого своя подготовка и своё правило.

## Тесты

Новых проверок нет. Сколько должно остаться:

| Каталог | Было | Станет | Из них с базой |
|---|---|---|---|
| `kernel` | 106 | 61 | 0 |
| `protocol` | 10 | 5 | 0 |
| `storage` | 42 | 32 | 22 |
| `modules/trade` | 1 | 1 | 0 |
| `server` | 40 | 35 | 27 |
| Всего | 199 | 134 | 49 |

Числа не сошлись — найти причину по таблицам выше, а не подгонять.

## Ограничения

- Имена тестов — `PascalCase`, комментарии и тексты `SCOPED_TRACE` — на русском, коротко. Формат — `.clang-format`, строки до 100 колонок.
- Менять только файлы тестов. Если тест не проходит, ошибка в слиянии: рабочий код не править.
- Проверки не ослаблять, сроки ожидания не увеличивать, `sleep` не добавлять.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте, а не решать самому.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `.github/`, `cmake/`, все `src/` и `include/`, общие файлы тестов `*.hpp`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake --preset tsan && cmake --build --preset tsan
setarch "$(uname -m)" -R ctest --preset tsan -R 'InfobaseTest|ConnectionPool|NetworkServer|LoginAttempts'
```

- Сборка без предупреждений, `ctest` показывает 134 теста, все проходят, `Skipped` нет.
- `grep -rhcE '^TEST(_F)?\(' --include='*Test.cpp' kernel protocol storage modules server | paste -sd+ | bc` печатает 134.
- Изменены только файлы `*Test.cpp`.

## Отчёт

Сохранить в `reports/stage-4/00-merge-tests.md`:

1. **Файлы** — изменённые.
2. **Команды и вывод** — последние строки, время `ctest` до и после. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — сколько было и стало по каталогам.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
