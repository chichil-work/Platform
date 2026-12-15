# Platform

Платформа автоматизации бизнес-процессов: сервер приложений и толстый нативный клиент на C++, данные хранятся в PostgreSQL.

## Требования

- Linux
- CMake ≥ 3.22
- GCC ≥ 11 или Clang ≥ 14
- Для тестов без доступа в интернет: пакеты `libgtest-dev libgmock-dev` (Debian/Ubuntu)

## Сборка

Команды выполняются из корня проекта.

```bash
cmake --preset debug
cmake --build --preset debug
```

Для оптимизированной сборки замените `debug` на `release`.

## Запуск

```bash
./build/debug/bin/platform_server
./build/debug/bin/platform_client
```

## Тесты

После сборки:

```bash
ctest --preset debug
```

## Опции CMake

| Опция | По умолчанию | Что делает |
|---|---|---|
| `PLATFORM_BUILD_TESTS` | `ON` | Собирать тесты |
| `PLATFORM_FETCH_DEPENDENCIES` | `ON` | Скачивать GoogleTest, если его нет в системе |

Опция передаётся при конфигурации и запоминается в каталоге сборки: `cmake --preset debug -DPLATFORM_BUILD_TESTS=OFF`.
