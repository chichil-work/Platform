# Этап 2 · Подзадача 01 — Подключение к PostgreSQL

## Цель

Добавить библиотеку `storage`: подключение к PostgreSQL, создание и удаление баз. Сервер при запуске подключается и показывает версию СУБД.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, позже добавится Windows (MSVC).
- `kernel/` — общая библиотека `platform_kernel` (алиас `platform::kernel`), она линкуется и в клиент, и в сервер. **В ней не должно быть зависимостей от БД, сети, UI и сторонних библиотек**: только стандартная библиотека C++.
- Публичные заголовки: `kernel/include/platform/kernel/*.hpp`, реализация: `kernel/src/*.cpp`, тесты: `kernel/tests/*.cpp` (GoogleTest, цель `platform_kernel_tests`). Новые файлы явно добавляй в `kernel/CMakeLists.txt` и `kernel/tests/CMakeLists.txt`.
- Пространство имён — `platform::kernel`.
- `storage/` — новая библиотека `platform_storage` (алиас `platform::storage`), единственное место, где используется `libpqxx`. С ней линкуются только сервер и тесты, **клиент — никогда**.
- Администратор не работает с PostgreSQL вручную: базы создаёт сам сервер. Учётной записи сервера нужно право `CREATEDB`.

## Зависимости

- Этап 1 выполнен.
- Пакеты `postgresql`, `libpqxx-dev` (7.8), `pkg-config`. Если их нет, остановись и напиши об этом в отчёте.

## Решения, под которые написана задача

- Отдельная библиотека (D-029), тесты с настоящим PostgreSQL (D-032), информационные базы (D-033).

## Что сделать

### `storage/include/platform/storage/`

```cpp
class StorageError : public std::runtime_error;          // StorageError.hpp

// Connection.hpp. Кодировка UTF-8, часовой пояс UTC.
class Connection {
public:
    explicit Connection(const std::string& connectionString);   // StorageError, если не удалось
    std::string serverVersion();
    pqxx::connection& native() noexcept;                        // только для кода storage/
    // перемещается, не копируется
};

// DatabaseServer.hpp
class DatabaseServer {
public:
    // Формат libpq "host=... user=...", без dbname. Пустая строка — локальный сервер.
    // Вид postgres://... не поддерживается: StorageError.
    explicit DatabaseServer(std::string connectionString);

    std::string version() const;
    bool databaseExists(const std::string& name) const;
    void createDatabase(const std::string& name) const;         // UTF-8
    void dropDatabase(const std::string& name) const;           // безвозвратно
    Connection connect(const std::string& database) const;
};
```

Имена баз проверяются через `kernel::isValidName`. Наружу выходят только `StorageError`, исключения `libpqxx` превращаются в них. Заголовки `libpqxx` в публичные заголовки не включать.

### CMake

Модуль `cmake/PlatformPqxx.cmake` (подключается в корневом `CMakeLists.txt`): `pkg_check_modules(libpqxx REQUIRED IMPORTED_TARGET GLOBAL libpqxx>=7.7)` и проверка, что программа с `throw pqxx::usage_error(...)` компонуется. Если нет, заголовки ждут `std::source_location`, а пакет собран без него (Ubuntu 24.04): в `PkgConfig::libpqxx` добавляется `PLATFORM_PQXX_NO_SOURCE_LOCATION`. Внутренний заголовок `Pqxx.hpp` при этом определении убирает `__cpp_lib_source_location` и включает `<pqxx/pqxx>`; напрямую `libpqxx` нигде не включать.

Также `add_subdirectory(storage)` после `protocol`. Сервер линкуется с `platform::storage`.

### Сервер

Печатает свою версию и версию PostgreSQL. Строка подключения — из переменной окружения `PLATFORM_POSTGRES`, по умолчанию пустая. При ошибке — сообщение в `stderr` и код 1.

### Остальные файлы

CI: пакеты `libpqxx-dev pkg-config postgresql`, запуск PostgreSQL и учётная запись с правом `CREATEDB` (без Docker: Docker Hub ограничивает скачивания), переменная `PLATFORM_TEST_POSTGRES`. Каталог `storage` — в команды `find` (CI, README) и в `HeaderFilterRegex`.

## Тесты

Строка подключения — из `PLATFORM_TEST_POSTGRES`. Если переменная не задана, тесты с БД пропускаются (`GTEST_SKIP`). Базы создаются с уникальными именами и удаляются после теста.

1. Версия сервера не пустая.
2. Создание, проверка существования, подключение и удаление базы.
3. Повторное создание, удаление несуществующей и подключение к несуществующей — `StorageError`.
4. Кодировка `UTF8`, часовой пояс `UTC`.
5. Без БД: неверные имена, адрес `postgres://` и недоступный сервер — `StorageError`.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`, файлы — по имени класса. Каждый заголовок начинается с `#pragma once`.
- Публичный API из задания не менять. Если он мешает решить задачу, опиши проблему в отчёте. Приватные детали — на твоё усмотрение.
- Не использовать расширения компилятора (`__int128`, `__builtin_*`) и платформенные API: код должен собираться и в MSVC.
- Не отключать предупреждения (`#pragma`, `-Wno-...`): исправлять код.
- Короткие комментарии на русском только там, где код не объясняет себя сам.
- Не устанавливай системные пакеты сам: напиши в отчёте, чего не хватает и какой командой это поставить.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, всё за пределами каталога `Platform`, а также файлы, которых нет в задании.

## Критерии приёмки

Из каталога `Platform`:

```bash
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
find kernel protocol storage server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- На каждый пункт раздела «Тесты» есть хотя бы один тест.

## Отчёт

Ответь строго в таком формате:

1. **Созданные и изменённые файлы** — список путей.
2. **Команды и вывод** — команды из критериев приёмки и последние строки их вывода.
3. **Тесты** — какой тест закрывает какой пункт раздела «Тесты».
4. **Отклонения от задания** — что и почему сделано иначе. Если отклонений нет, так и напиши.
5. **Проблемы и вопросы** — что не получилось или осталось неясным.
