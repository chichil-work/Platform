# Platform

Платформа автоматизации бизнес-процессов: сервер приложений и толстый нативный клиент на C++, данные хранятся в PostgreSQL.

Пошаговые инструкции: `docs/guide.html`. Архитектура и план: `docs/architecture.html`.

## Требования

- Linux: и для сервера, и для клиента. Под Windows собирается только клиент, пресеты `windows-debug`, `windows-release` и `windows-clang`: `docs/guide.html`, «Машина с Windows»
- CMake ≥ 3.22
- C++20: GCC 13 (Ubuntu 24.04) или GCC 15 (Ubuntu 26.04), под Windows — MSVC и Clang из Visual Studio 2026. CI собирает всеми четырьмя, другие компиляторы не проверяются
- Protobuf: пакеты `protobuf-compiler libprotobuf-dev` (Debian/Ubuntu)
- Boost ≥ 1.81 (Asio) и OpenSSL 3: пакеты `libboost-dev libssl-dev` (Debian/Ubuntu)
- PostgreSQL 16 или 18: пакеты `postgresql libpqxx-dev pkg-config` (Debian/Ubuntu)
- Для тестов без доступа в интернет: пакеты `libgtest-dev libgmock-dev` (Debian/Ubuntu)
- Qt 6.4 или новее для клиента с окнами: пакеты `qt6-base-dev qt6-translations-l10n` (Debian/Ubuntu), для тестов ещё `fonts-dejavu-core`; под Windows — `docs/guide.html`, «Машина с Windows». Без Qt: `-DPLATFORM_BUILD_DESKTOP=OFF`

## Сборка

Команды выполняются из корня проекта.

```bash
cmake --preset debug
cmake --build --preset debug
```

Для оптимизированной сборки замените `debug` на `release`.

## PostgreSQL

Серверу нужна учётная запись PostgreSQL с правом создавать базы. Один раз после установки:

```bash
sudo -u postgres createuser --createdb "$USER"
```

Базы сервер создаёт сам. Если PostgreSQL на другой машине, адрес задаёт строка `postgres = host=db.local user=platform` в файле настроек `/etc/platform/server.conf` (другой файл — `--config ФАЙЛ` перед командой). Пароль храните в `~/.pgpass`, в файл настроек он не пишется.

## Запуск

Прикладных модулей в этом репозитории нет: они в `platform-modules` и собираются с готовой платформой. Поэтому платформу сначала ставят в отдельный каталог, а потом в него же ставят модули, как — в `README.md` того репозитория:

```bash
cmake --install build/debug --prefix ~/platform-dev/platform
```

У каждой базы свой набор модулей. Его задаёт файл `infobases/ИМЯ.conf` рядом с файлом настроек сервера, для базы `demo` — `/etc/platform/infobases/demo.conf` со строкой `modules = trade`. Без этого файла базу не создать, сервер напечатает его образец. Как держать настройки в своём каталоге — `docs/guide.html`, «Настройки, один раз».

```bash
~/platform-dev/platform/bin/platform_server create-infobase demo   # один раз
~/platform-dev/platform/bin/platform_server run        # уходит в фон, терминал свободен
~/platform-dev/platform/bin/platform_server status     # работает ли сервер
~/platform-dev/platform/bin/platform_server stop
~/platform-dev/platform/bin/platform_client server-info АДРЕС ПОРТ СЕРТИФИКАТ   # проверить связь
~/platform-dev/platform/bin/platform_client connect АДРЕС ПОРТ СЕРТИФИКАТ demo admin   # работать с записями
```

На компьютеры пользователей клиента ставит загрузчик `platform`. Он работает с сервером, запущенным из поставки: `docs/admin.html`, «Клиент на компьютере пользователя».

Клиентов по сети сервер принимает, если в файле настроек есть `certificate` и `key`; как их создать — там же.

Все команды сервера: `platform_server help`, подробно — `docs/admin.html`.

## Тесты

После сборки:

```bash
ctest --preset debug
```

Тесты хранилища и сервера работают с настоящим PostgreSQL: создают временные базы и удаляют их. Без переменной они пропускаются:

```bash
export PLATFORM_TEST_POSTGRES="host=/var/run/postgresql"
```

Чтобы посмотреть на базу после теста, задайте `PLATFORM_TEST_KEEP_DATABASES=1`: тест напечатает её имя и не удалит её. Потом удалите сами: `dropdb <имя>`.

## Проверка качества

Пресет `asan` собирает проект с ASan и UBSan и считает предупреждения ошибками:

```bash
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
```

Пресет `tsan` собирает с ThreadSanitizer и ищет гонки между потоками. `setarch` нужен, потому что libtsan из GCC 13 на новых ядрах иначе не запускается:

```bash
cmake --preset tsan && cmake --build --preset tsan
setarch "$(uname -m)" -R ctest --preset tsan -R 'InfobaseTest|AsyncConnection|ConnectionPool|NetworkServer|LoginAttempts'
```

Форматирование и проверка стиля (нужны `clang-format` и `clang-tidy`):

```bash
# отформатировать
find kernel passport protocol storage server client ui package \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format -i

# только проверить
find kernel passport protocol storage server client ui package \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror

# статический анализ, после сборки debug; файлы для Windows на Linux не собираются
find kernel passport protocol storage server client ui -name '*.cpp' ! -name '*Windows.cpp' -print0 | xargs -0 clang-tidy -p build/debug
```

При каждом push GitHub Actions собирает на Ubuntu 24.04 и 26.04 пресеты `debug`, `release`, `asan` и `tsan`, под Windows — три пресета клиента, запускает тесты (под `tsan` — только тесты, где работают потоки) и проверяет формат (`.github/workflows/ci.yml`). Из ветки `dev` и по метке версии он ещё и выкладывает пакеты.

## Пакет для разработчиков модулей

Модуль можно писать без исходников платформы: ему хватает пакета с сервером, клиентом, заголовками и библиотеками. Собрать его после сборки `release`:

```bash
cpack --config build/release/CPackConfig.cmake
```

Архив появится в `build/release/package`. Что внутри и как собрать с ним модуль — `package/README.md`. Как CI выпускает пакеты и новые версии — `docs/guide.html`, «Пакет платформы».

## Опции CMake

| Опция | По умолчанию | Что делает |
|---|---|---|
| `PLATFORM_BUILD_TESTS` | `ON` | Собирать тесты |
| `PLATFORM_BUILD_SERVER` | `ON` на Linux | Собирать сервер. `OFF` — только клиент, без PostgreSQL и libpqxx; на Windows пока только `OFF` |
| `PLATFORM_FETCH_DEPENDENCIES` | `ON` | Скачивать GoogleTest, если его нет в системе |
| `PLATFORM_WARNINGS_AS_ERRORS` | `OFF` | Считать предупреждения ошибками |
| `PLATFORM_ENABLE_SANITIZERS` | `OFF` | Включить ASan и UBSan (GCC и Clang) |
| `PLATFORM_ENABLE_THREAD_SANITIZER` | `OFF` | Включить ThreadSanitizer (GCC и Clang), не вместе с ASan |
| `PLATFORM_PACKAGE_LABEL` | пусто | Что написать в имени пакета вместо версии; CI пишет `dev` |
| `PLATFORM_PACKAGE_COMMIT` | пусто | Номер коммита для `platform.txt` в пакете |

Опция передаётся при конфигурации и запоминается в каталоге сборки: `cmake --preset debug -DPLATFORM_BUILD_TESTS=OFF`.
