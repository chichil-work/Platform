# Этап 3 · Подзадача 6a — Потоки баз и разбор NetworkServer

## Цель

Медленная информационная база не задерживает остальные: у каждой свои рабочие потоки. `NetworkServer.cpp` разделён на части, чтобы в 3.6b и 3.7 было куда добавлять код.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- `server/src/NetworkServer.cpp` (645 строк) — всё сразу: сертификат, приём соединений, класс `Session`, разбор запросов, перевод ответов и ошибок в Protobuf.
- Сетевой код работает в одном потоке (`State::context`). Всё долгое уходит в `State::workers` — `asio::thread_pool` на `kWorkers = 4` потока, общий для всех баз: Fetch, Commit, вход, проверка пароля (scrypt), открытие закрытой базы.
- `OpenInfobase` (`InfobaseManager.hpp`) — открытая база: пул подключений `pool()`, счётчик неверных входов `loginAttempts()`. Живёт в `InfobaseRegistry`, сессии держат `shared_ptr`.
- `ConnectionPool::acquire()` ждёт свободного подключения и занимает рабочий поток. Поэтому сейчас `pool_size` больше 4 ничего не ускоряет, а четыре долгих запроса к одной базе останавливают все.
- `asio::awaitable`-обёртки в `State` (`findCandidate`, `checkPassword`, `fetch`, `commit`, `openInfobase`) нужны только затем, чтобы выполнить обычную функцию в пуле потоков.
- Перевод `kernel::Uuid` в 16 байт и обратно написан отдельно в `NetworkServer.cpp`, `client/src/ServerConnection.cpp` (дважды) и `protocol/src/RecordCodec.cpp`.

## Зависимости

Подзадача 3.6 выполнена и закоммичена.

## Решения, под которые написана задача

- **D-061.** Базы работают независимо: беда одной не мешает другим.
- **D-062.** `pool_size` — сколько подключений к PostgreSQL открывает одна база.
- **D-083 (принято).**
  - У каждой открытой базы свои рабочие потоки, их столько же, сколько подключений в её пуле. В них идут Fetch, Commit и поиск логина.
  - Общий пул из двух потоков — только для открытия закрытой базы и проверки пароля.
  - Поток базы никогда не ждёт подключения: потоков не больше, чем подключений.

## Что сделать

Поведение сервера для клиента не меняется.

1. `protocol/include/platform/protocol/UuidBytes.hpp`, `protocol/src/UuidBytes.cpp`: `std::string uuidToBytes(const kernel::Uuid&)` и `std::optional<kernel::Uuid> uuidFromBytes(std::string_view)` (nullopt — не 16 байт). Заменить ими все копии. Без Protobuf в заголовке.
2. Каталог `server/src/network/` для внутренних файлов сети. Только в них и в `NetworkServer.cpp` можно подключать Boost и Protobuf:
   - `RunOnWorkers.hpp` — шаблон `runOnWorkers(asio::thread_pool&, function) -> asio::awaitable<результат>`: выполняет обычную функцию в пуле и возвращает её результат или исключение в поток сети. Обёртки `State` из контекста удалить. Функция хранится в кадре корутины: все захваченные данные — по значению;
   - `ServedInfobase.hpp/.cpp` — база, с которой работают сессии: `std::shared_ptr<OpenInfobase>` и её `asio::thread_pool`. Одна на базу, пока есть хоть одна сессия. Деструктор дожидается своих потоков;
   - `Replies.hpp/.cpp` — перевод в сообщения и обратно: `setError`, разбор `Fetch` и `Commit` в типы `protocol::` и `kernel::`, сборка `Fetched`, `Committed`, `CommitRejected`. Без корутин и состояния;
   - `Session.hpp/.cpp` — одно соединение: чтение, выбор обработчика, запись, вход, остановка.
3. `NetworkServer.cpp` — сертификат, приём соединений, список сессий и обслуживаемых баз, запуск и остановка.
4. `OpenInfobase` получает `std::size_t poolSize() const`. `ServedInfobase` создаёт столько же потоков.
5. `kWorkers` → `kSharedWorkers = 2`.
6. Остановка: сначала заканчиваются сессии, затем потоки баз, затем общий пул. Потоки создаются с заблокированными `SIGINT` и `SIGTERM` (`StopSignalsBlock`): `ServedInfobase` создаётся уже после `start()`, поэтому блокировка нужна и там.
7. `server/CMakeLists.txt`: новые файлы и `platform_asio_sources` для каждого `.cpp`, где есть Asio.

## Тесты

- `InfobaseTest.SlowInfobaseDoesNotStopOthers` (`server/tests/NetworkServerTest.cpp`): две базы, реестр с пулом 1. В первой тест держит `LOCK TABLE trade_product IN ACCESS EXCLUSIVE MODE` своим подключением, пять клиентов отправляют Fetch к ней (из `std::async`). Fetch клиента второй базы отвечает раньше, чем снята блокировка. Затем блокировка снимается, и все пять получают ответ. Пять, а не один: столько запросов заняло бы все четыре прежних общих потока. `InfobaseTest` даёт одно имя `name_`; имя второй базы — `name_ + "_b"`.
- Остальные сетевые тесты не меняются: они и проверяют, что разбор файла ничего не сломал.

Тестов станет 191.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- `client/include` и `server/src/*.hpp` (без подкаталога `network`) — без Boost, OpenSSL и Protobuf.
- Сессии, список баз и сокеты — только из потока сети. Подключения к PostgreSQL — только из рабочих потоков.
- GCC 13: исключение из `co_await` ловить, а отвечать клиенту после блока `catch`, как сделано сейчас: `co_await` внутри `catch` запрещён стандартом.
- Тексты ошибок и строки журнала сервера не менять.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, файлы `.proto`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- `grep -rn 'boost\|openssl\|pb\.h' client/include server/src/*.hpp` ничего не находит.
- `grep -rn 'reinterpret_cast<const char\*>' server/src client/src` не находит перевода `Uuid`.
- В `NetworkServer.cpp` нет разбора `Fetch` и `Commit`.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
