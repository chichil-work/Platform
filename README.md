# Platform

Платформа автоматизации бизнес-процессов: сервер приложений и толстый нативный клиент на C++, данные хранятся в PostgreSQL.

## Требования

- Linux
- CMake ≥ 3.22
- GCC ≥ 11 или Clang ≥ 14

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
