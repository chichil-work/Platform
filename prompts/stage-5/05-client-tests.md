# Этап 5 · Подзадача 5 — Тесты клиента без сервера

## Цель

Тесты клиента, которым не нужны PostgreSQL и сервер приложений, лежат в `client/tests` и проходят одинаково под Linux и Windows.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень репозитория — каталог `Platform`.
- Под Windows собираются только `kernel`, `protocol`, `client` и общие части модулей. Все тесты клиента лежат в `server/tests`, поэтому под Windows не проверяются ни соединение, ни черновики, ни разбор команд.
- Из них сервер по существу не нужен четырём: `Drafts.FollowSchemaChanges`, `ConsoleInput.ParsesList`, `AsyncConnection.ReportsLostServer`, `AsyncConnection.DestroyedConnectionIsSilent`. Второй берёт схему у сервера, последние два запускают настоящий сервер без базы.
- `TestCertificate.hpp` и `TestFolder.hpp` нужны и тем тестам, которые остаются в `server/tests`.
- Файлы черновиков (`DraftStore` в `client/src/Drafts.*`) и блокировку каталога (`FileLock`) проверяет только `WorkspaceKeepsDrafts`, с PostgreSQL. Под Windows у них своя реализация, `UserFilesWindows.cpp`.
- Отказ клиенту другой версии (`requireSameVersion` в `client/src/Requests.cpp`) не проверяет ни один тест.

## Зависимости

5.4, 5.4c.

## Решения, под которые написана задача

- **D-111.** Тесты, которым не нужны сервер и PostgreSQL, запускаются на обеих ОС.
- **D-098.** Одно правило — один тест на самом нижнем уровне, части отделяет `SCOPED_TRACE`.
- **D-071.** Клиент другой версии не работает.

## Что сделать

### Шаг 1. Каталог `client/tests`

- `CMakeLists.txt`: программа `platform_client_tests` через `platform_add_test`, цели `platform::client_console`, `platform::client_core`, `platform::transport`. Подключается из `client/CMakeLists.txt`, если включена `PLATFORM_BUILD_TESTS`. Внутренние заголовки клиента видны через `platform::client_console`.
- Сюда переходят `TestCertificate.hpp` и `TestFolder.hpp`, пространство имён — `platform::client::test`. `server/tests` получает этот каталог в пути заголовков, как уже получает `storage/tests`.

### Шаг 2. Заглушка сервера — `client/tests/StubServer.hpp`

- Слушает свободный порт 127.0.0.1 со своим `TestCertificate`, соединений может быть несколько. Сообщения читает и пишет через `protocol::MessageChannel`.
- Поведение после рукопожатия TLS: молчит; закрывает соединение на первом запросе; отвечает — на `ServerInfoRequest` заданной версией, на остальное ошибкой `Internal`.

### Шаг 3. Тесты

- `AsyncConnectionTest.cpp`: `ReportsLostServer` и `DestroyedConnectionIsSilent` с заглушкой вместо сервера. `AsyncClientWorks` остаётся в `server/tests`.
- `DraftsTest.cpp`: `FollowSchemaChanges` без изменений.
- `ConsoleInputTest.cpp`: `ParsesList` со своей маленькой схемой, без модуля `trade`.

## Тесты

Новые проверки:

- `ReportsLostServer` — сервер закрыл соединение посреди запроса; сервер другой версии получает отказ `VersionMismatch`;
- `Drafts.FilesPassToNextProgram` — в файлах ничего не прочитать; каталог работающей программы другая не забирает; после её завершения черновики переходят к следующей, но не к другому пользователю; черновик заменяется целиком; повреждённый файл распознаётся и убирается. Путь — с русскими буквами. Проверку «в файлах ничего не прочитать» из `WorkspaceKeepsDrafts` убрать: здесь она уровнем ниже.

## Ограничения

- C++20, `clang-format` 18, комментарии на русском и только там, где код сам не объясняет причину.
- Никаких `#ifdef` по ОС: тесты на обеих ОС одни и те же (D-110).
- Имена наборов не менять: по ним `tsan` отбирает тесты с потоками.
- Промпт чего-то не покрывает или расходится с кодом — остановиться и написать вопрос в отчёте, а не решать самому.
- Не выполнять `git commit`, `git push` и не менять настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, `.github/`, `kernel/`, `protocol/`, `storage/`, `modules/`, `server/src/`. `client/src/` — только если тест найдёт ошибку, с описанием в отчёте.

## Критерии приёмки

- Linux: `release` и `asan` на GCC 13 и 15, `tsan` на GCC 15. Windows: три пресета. Все тесты зелёные, предупреждений нет.
- Тесты `platform_client_tests` на обеих ОС одни и те же и проходят без `PLATFORM_TEST_POSTGRES`.

## Отчёт

Сохранить в `reports/stage-5/05-client-tests.md`:

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — итог каждой команды и ручной проверки. Что не запускалось, так и написать.
3. **Отклонения от задания** — или «нет».
4. **Проблемы и вопросы.**
