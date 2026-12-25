# Этап 4 · Подзадача 9 — Список: сеть и клиент

## Цель

Клиент получает список записей с сервера частями и показывает его в консоли командой `list`. Запись открывают по номеру строки. Открытый список виден на всех устройствах пользователя, как и открытая запись.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux: Ubuntu 24.04 (GCC 13) и 26.04 (GCC 15).
- `kernel/include/platform/kernel/RecordList.hpp` — запрос `ListQuery` и ответ `ListPage`. `storage::readList` (`storage/src/RecordList.cpp`) проверяет запрос, учитывает права и читает часть. Сделано в 4.8.
- `protocol/proto/platform/protocol/` — сообщения, `RecordMessages.hpp` и `RecordCodec.cpp` — перевод между ними и типами `kernel`.
- `server/src/network/Session.cpp` — разбор запросов соединения: `answer`, `perform`. `Replies.cpp` — чтение запросов и запись ответов. `server/src/Fetch.cpp` — образец чтения с правами.
- `client/src/Requests.cpp` — перевод запросов и ответов, общий для `ServerConnection` (ждёт ответа, для тестов) и `AsyncConnection` (не ждёт).
- `client/include/platform/client/Workspace.hpp` — рабочее место. `sendForms` сообщает серверу об открытых и закрытых формах, `takeForms` принимает его список. Формы-списки (`FormKind::List`) сервер и протокол уже знают (4.6), рабочее место их пропускает.
- `client/src/Console.cpp` — диалог, работает только через `Workspace`.

## Зависимости

4.6 и 4.8.

## Решения, под которые написана задача

- **D-097.** Часть до 500 строк, продолжение по значению сортировки и id. Общего числа строк нет.
- **D-102.** Без указаний — поля списка из описания Record, созданные последними первыми, вместо ссылки — представление записи.
- **D-066.** Без права читать Record список пуст, как у пустой таблицы; без права на Record, куда ведёт ссылка, виден только id.
- **D-095.** Открытый список — форма рабочего места: Record без отбора и места в списке, они у каждого устройства свои.
- **D-093.** Запрос без ответа после обрыва связи уходит ещё раз.
- **D-106.** Поле вида «текст» приходит в список первыми 200 символами и многоточием; до 100 условий в запросе; поле в запросе не повторяется.

## Что сделать

### Шаг 1. Пределы

- `RecordList.hpp` в `kernel`: `kMaxListConditions = 100`, `kMaxListText = 200`.
- `ListSelect::Column::maxLength`; `PostgresDialect::selectList` отдаёт `CASE WHEN length(x) > N THEN left(x, N) || '…' ELSE x END`. `readList` задаёт предел у полей вида «текст».
- `readList` отказывает (`KernelError`), если условий больше 100, поле повторяется или в тексте условия «содержит» есть нулевой байт либо не UTF-8.

### Шаг 2. Протокол

- `records.proto`: `Comparison` (0 — не задано), `ListCondition`, `ListPosition`, `ListCell`, `ListRow`. `envelope.proto`: `List` (номер 26) и `Listed` (27).
- `toMessage` и `fromMessage` для `ListQuery` и `ListPage`. Неизвестное сравнение, неверный id, ячейка или место без значения — `ProtocolError`.

### Шаг 3. Сервер

- `server/src/List.hpp`, `List.cpp`: `listRecords(pool, schema, user, query)` — права и чтение в одной транзакции `beginSnapshot()`.
- `Session::list`: до входа — `BadRequest`; `KernelError` и `ProtocolError` — `BadRequest` с текстом; ответ больше 16 МиБ — `ResponseTooLarge`.

### Шаг 4. Клиентская библиотека

- `list` в `ServerConnection` и `AsyncConnection`. Ответ, в котором строк больше, чем просили, или ячеек не столько, сколько полей, — нарушение протокола.
- `Workspace::list(query, done)` — запрос к серверу каждый раз: строки в кэш не попадают.
- `Workspace::lists()`, `openList(record)`, `closeList(record)` и событие `listsChanged`. Открыть и закрыть можно без связи: сервер узнает после подключения. Событие приходит, только если список изменило другое устройство.

### Шаг 5. Консоль

Разбор набранного перенести из `Console.cpp` в `client/src/ConsoleInput.hpp` и `ConsoleInput.cpp` без изменений и добавить туда `parseList`.

- `list RECORD [УСЛОВИЕ ...]`. Условия: `ПОЛЕ=ЗНАЧЕНИЕ`, `!=`, `>`, `<`, `~` — содержит, `ПОЛЕ=` — пусто, `ПОЛЕ!=` — не пусто. Ещё `sort:ПОЛЕ`, `sort:-ПОЛЕ` — по убыванию, `fields:ПОЛЕ,ПОЛЕ`, `rows:ЧИСЛО` (без него 20), `deleted`.
- Строка: `  1. title=Болт  unit=шт  created_at=…  id=…`, у помеченной — «, помечена на удаление». Есть ещё — «Это не все, дальше - more». Ничего нет — «Записей нет».
- `more` — следующая часть, нумерация продолжается. `open НОМЕР` — запись из показанного списка.
- Показанный список открывается на всех устройствах, `close RECORD` его закрывает. `opened` печатает и списки. При входе — «Открытые списки: …», по событию — «Открытые списки изменились на другом устройстве: …».

## Тесты

1. **`InfobaseTest.WorkspaceReadsLists`**, новый, с PostgreSQL, модули настоящие: порядок и части; связь оборвалась до ответа — запрос повторился; неверный запрос не рвёт связь; пользователь без права получает пустую часть; без права на единицы виден только id; открытые списки — два устройства, закрытие и открытие без связи, перезапуск сервера.
2. **`ConsoleInput.ParsesList`**, новый, без базы и сети: каждый вид условия и настройки, неверный ввод.
3. Дополнить: `RecordListTest` (длинный текст, повтор поля, 101 условие, нулевой байт), `RecordCodec.RoundTrip` и `RecordCodec.RejectsInvalidMessages` (запрос и часть списка), `InfobaseTest.ConsoleClientsEditSameRecord` (`list`, `more`, `open НОМЕР`, `close RECORD`), отказ до входа в `InfobaseTest.ClientFetches`.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля классов — `camelCase_`, константы — `kPascalCase`.
- Комментарии — на русском, коротко, в стиле соседних. Формат — `.clang-format`, строки до 100 колонок.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `cmake/`, `.github/`, `modules/`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
export PLATFORM_TEST_POSTGRES="host=/var/run/postgresql"
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake --preset tsan && cmake --build --preset tsan
setarch "$(uname -m)" -R ctest --preset tsan -R 'InfobaseTest|AsyncConnection|ConnectionPool|NetworkServer|LoginAttempts'
```

Без `PLATFORM_TEST_POSTGRES` тесты с базой пропускаются молча. Сборка без предупреждений, все тесты проходят.

## Отчёт

Сохранить в `reports/stage-4/09-list-client.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки. Если сборка и тесты не запускались, так и написать.
3. **Тесты** — что проверяет каждый, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
