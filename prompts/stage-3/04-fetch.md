# Этап 3 · Подзадача 4 — Fetch по id

## Цель

Вошедший пользователь читает записи по id. Клиент называет версии, которые у него уже есть, и по каждой записи получает одно из трёх: «актуально», снимок записи или «записи нет».

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- 3.2–3.3: `protocol/proto/platform/protocol/envelope.proto`, `server/src/NetworkServer.cpp` (сессия, `workers`, Handshake, Auth), `client/…/ServerConnection.hpp`.
- `protocol/proto/platform/protocol/records.proto` и `RecordCodec.cpp`: снимок записи в Protobuf. Перевод в сообщение и обратно лежит в безымянном пространстве имён.
- `storage::RecordStorage`: `load`, закрытый `readVersion`.
- Сейчас тестов 187.

## Зависимости

Подзадача 3.3 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-067.** Fetch по id: клиент называет известную версию, ответ — «актуально», новый снимок или «записи нет». Текст ошибок СУБД клиенту не уходит.
- **D-070.** У клиента в этапе 3 только библиотека протокола. Отбор и сортировка списков — этап 4.
- **D-078.** Пакет до 1000 записей. Результаты идут в порядке запроса. «Актуально» — только при равных версиях. Помеченная на удаление запись приходит снимком. Неизвестный Record, id не из 16 байт или больше 1000 записей — `BadRequest` на весь запрос. Ответ больше 16 МиБ заменяется на `ResponseTooLarge`. Fetch доступен только после входа, прав до 3.6 нет.

## Что сделать

1. `protocol`:
   - в `envelope.proto` — импорт `records.proto`; сообщения `Fetch`, `FetchItem`, `UpToDate`, `Missing`, `FetchResult` (oneof), `Fetched`; поля 11 и 12 `Envelope`; код `ERROR_CODE_RESPONSE_TOO_LARGE = 9`;
   - в `Protocol.hpp` — `kMaxFetchItems`, `ErrorCode::ResponseTooLarge`, `FetchItem`, `FetchStatus`, `FetchResult` (без Protobuf);
   - новый `RecordMessages.hpp` (в `platform_transport`) — `toMessage` и `fromMessage` для `v1::RecordSnapshot`. Реализация в `RecordCodec.cpp`: `encode` пользуется `toMessage`, `fromMessage` превращает `KernelError` в `ProtocolError`.
2. `storage`: открытый `RecordStorage::version(record, id)`; 0 значит, что записи нет.
3. `server`:
   - `Fetch.*`: `fetchRecords(pool, schema, items)`. Одна транзакция без фиксации. Сначала читается только версия, снимок — только если версия другая.
   - в `NetworkServer`: копия `kernel::Schema` в `State`. Обработка `kFetch`: до входа — `BadRequest`; затем проверка числа записей, id и Record. Работа идёт в `workers`, туда передаются копии. Ошибка — запись в журнал «Не удалось прочитать записи: …» и `Internal`. Ответ больше `kMaxMessageBytes` — `ResponseTooLarge`.
4. `client`: `ServerConnection::fetch(items)`. Ответ с другим числом результатов, без результата или со снимком чужой записи — `ProtocolError`.

## Тесты

- `InfobaseTest.ClientFetches` (`server/tests/NetworkServerTest.cpp`) проверяет:
  - Fetch до входа;
  - снимок администратора и id, которого нет, в одном пакете;
  - «актуально» при той же версии и снимок при другой;
  - пустой пакет;
  - неизвестный Record;
  - 1001 запись;
  - что соединение после отказов живо.
- `ResponseTooLarge` не тестируется: для него нужен ответ больше 16 МиБ.

Тестов станет 188.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- Номера полей Protobuf не меняются.
- `client/include` и `server/src/*.hpp` — без Boost, OpenSSL и Protobuf.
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
- `grep -rn 'boost\|openssl\|pb\.h' client/include server/src/*.hpp` ничего не находит.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
