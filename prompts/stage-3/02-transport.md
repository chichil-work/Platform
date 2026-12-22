# Этап 3 · Подзадача 2 — Транспорт и Handshake

## Цель

Клиент подключается к `platform_server run` по TCP + TLS, узнаёт версию сервера и выбирает информационную базу. Чтение и запись данных, вход пользователя — следующие подзадачи.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- `protocol/`: `RecordCodec`, `ProtocolError`, `kMaxMessageBytes` (16 МиБ), один файл `records.proto`.
- `server/src/InfobaseManager.*`: `openAll(poolSize)` проверяет базы, ничего не меняя, и открывает готовые (`OpenInfobase`: блокировка таблиц и пул). `server/src/CommandLine.cpp`: `runServer`. `server/src/Settings.*`: файл «ключ = значение».
- `client/`: программа `platform_client`, печатает версию.
- Сейчас тестов 178.

## Зависимости

Подзадачи 3.1–3.1e выполнены и закоммичены. Пакеты: `libboost-dev libssl-dev`.

## Решения, под которые написана задача

- **D-061.** Один процесс обслуживает все базы, всё своё у базы — в `OpenInfobase`.
- **D-062.** Настройки — в файле; при остановке сервер дожидается начатых запросов.
- **D-063.** Boost.Asio на сопрограммах C++20 и OpenSSL. Один порт, только TLS 1.2 и новее. Кадр — 4 байта длины (старший первым) и `Envelope`. Ответ несёт номер запроса. Кадр больше 16 МиБ рвёт соединение. Handshake — за 10 секунд, без сообщений — 5 минут, продлевает `Ping`. Клиент проверяет сертификат по своему файлу доверенных.
- **D-064.** Клиент и сервер сверяют отпечаток схемы — хеш канонического описания всех Record.
- **D-067.** Ошибка — код и русский текст; текст СУБД клиенту не уходит.
- **D-070.** Клиент этапа 3 — библиотека протокола для тестов и консоли.
- **D-071.** `ServerInfo` можно спросить до входа, его формат не меняется никогда. Клиент другой версии не работает.
- **D-072.** К закрытой базе — отказ «не обновлена под версию сервера», перед ним повторная проверка базы.
- **D-076.** Порт 7430. Нет сертификата в настройках — сеть выключена. Описание схемы строит `kernel`, SHA-256 — `protocol`. До Handshake кадр не больше 64 КиБ. База, появившаяся после запуска, открывается при первом клиенте.

## Что сделать

1. `kernel`: `std::string describeSchema(const Schema&)` — текст из имён, типов, обязательности и табличных частей. Всё по алфавиту; модуль-владелец и прежние имена в текст не входят.
2. `protocol`:
   - `server_info.proto` (`ServerInfoRequest`, `DeliveryFile`, `ServerInfo`) и `envelope.proto` (`ErrorCode`, `Error`, `Ping`, `Pong`, `Handshake`, `HandshakeAccepted`, `Envelope`);
   - `Protocol.hpp`: `kProtocolVersion`, `kDefaultPort`, `kMaxGreetingBytes`, `enum class ErrorCode`, `schemaFingerprint(schema)`;
   - отдельная цель `platform::transport`: `MessageChannel` — чтение и запись `Envelope` поверх TLS, срок соединения. Заголовок тянет Asio и protobuf, поэтому подключается только `PRIVATE`.
3. Корневой `CMakeLists.txt`: `find_package(OpenSSL 3.0)`, `find_package(Boost 1.81)` (только заголовки), `find_package(Threads)`. Пакеты — в `ci.yml`. Файлы, которые подключают Asio, перечислить в `platform_asio_sources(...)` (`cmake/PlatformWarnings.cmake`): GCC 13 выдаёт по ним ложное `-Wnull-dereference`.
4. `Settings`: ключи `address`, `port`, `certificate`, `key`. `certificate` и `key` — только вместе.
5. `InfobaseManager::open(name, poolSize)` — то же, что `openAll`, но для одной базы; `nullopt`, если её нет в списке.
6. `InfobaseRegistry`: открытые базы работающего сервера. `open(name)` отдаёт открытую или проверяет закрытую; закрытые проверяются по одной, остальным — `Refusal::Checking`. Чужой код не вызывать под замком списка.
7. `NetworkServer`: конструктор занимает адрес и читает сертификат (`NetworkError`), `start()`, `stop()`. Соединения — в одном потоке, проверка баз — в пуле потоков. SIGINT и SIGTERM в потоках сервера заблокированы: их ждёт `main`. `ServerInfo` и `Ping` до Handshake срок не продлевают. Отказ в Handshake соединение не закрывает.
8. `runServer`: сеть запускается, если задан сертификат, иначе строка «Сеть выключена: в настройках нет certificate и key». Порядок остановки: сеть, базы, блокировка списка.
9. `client`: библиотека `platform::client_core` с `ServerConnection` (`serverInfo`, `openInfobase`, `ping`; `ConnectionError`, `ServerError` с кодом). В заголовке нет Asio и protobuf. `platform_client server-info АДРЕС ПОРТ СЕРТИФИКАТ`.

## Тесты

- `Protocol.FingerprintDependsOnlyOnRecordDescriptions`: порядок полей не важен, любое изменение поля или табличной части меняет отпечаток.
- `InfobaseTest.ClientChoosesInfobase`: `ServerInfo` до Handshake; отказы «нет базы», «другая схема», «база уже выбрана»; успех; второй клиент.
- `InfobaseTest.ClosedInfobaseOpensAfterUpdate`: отказ «не обновлена», `update`, успех на том же соединении без перезапуска; база занята сервером.
- `NetworkServer.ClosesWrongConnections` (без PostgreSQL): чужой сертификат, ошибка СУБД без подробностей, слишком большой и испорченный кадр, молчащий клиент.
- `SettingsTest`, `CommandLineTest` — дополнить существующие.
- Сертификат тест создаёт сам (`TestCertificate.hpp`), порт — свободный (0).

Тестов станет 182.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- Номера полей в `.proto` не менять и не использовать повторно.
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
- `grep -rn 'boost\|openssl' client/include server/src/*.hpp` ничего не находит.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
