# Отчёт 7.4. Права, меню и вкладки

Дата: 2027-01-02. Статус: принята владельцем 2027-01-02 вместе с D-156.

## Что сделано

| Файл | Что |
|---|---|
| `protocol/…` | Протокол 6: `CatalogRecord {record, change, mark_deleted}` |
| `server/src/List.cpp`, `network/Replies.cpp` | Права в каталоге |
| `client/…/Catalog*`, `Requests.cpp` | `CatalogItem::change`, `markDeleted` |
| `client/…/Tabs.{hpp,cpp}` | Порядок вкладок |
| `client/…/ClientSession*` | `watchForms`, `takeFormsNotice` |
| `ui/src/CatalogMenu.*`, `WorkArea.*` | Меню и вкладки |
| `ui/src/MainWindow*`, `Desktop*` | Место для рабочей области, возвращение в окно |
| `TabsTest`, `CatalogMenuTest`, `WorkAreaTest`, `NetworkServerTest` | Тесты |

## Проверка

| Где | Итог |
|---|---|
| Ubuntu 26.04, GCC 15, `release` и `asan` | 149/149 |
| Ubuntu 26.04, `tsan` | 41/41 |
| Ubuntu 24.04, GCC 13.3, `release` и `asan` | 149/149 |
| `platform-modules` на обеих Ubuntu | 5/5, `trade` годен |
| Windows, `windows-debug`, `windows-release`, `windows-clang` | по 75/75 |
| `clang-format-18` по `client`, `ui`, `server`, `protocol` | чисто |

Снимок окна с меню и вкладками из Linux просмотрен.

Два сбоя не объяснены до конца:
- `windows-release` один раз падал в `SessionDialog.SignInWithoutServerCanBeRepeated`; после `--clean-first` и дальше проходит. Вероятно, мешали остатки прерванной сборки.
- Первая сборка `asan` на 24.04 завершилась `BUILD FAILED` без ошибки в журнале; повторная прошла. Вероятно, она пересеклась с прогоном, прерванным по времени.

## Не проверено

- Окна на настоящем экране, скрытие меню на узком окне, Ctrl+W.
- CI.

## Отклонения и границы

- Вкладка с несохранёнными правками не закрывается: вопрос «Сохранить / Отложить / Не сохранять» — 7.8.
- Права изменения и пометки удаления клиент получает, но выключать пока нечего: кнопки появятся в 7.5 и 7.6.
