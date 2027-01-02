# Отчёт 7.3.1. Подключения в окне входа

Дата: 2027-01-02. Статус: принята владельцем 2027-01-02.

## Что сделано

`platform_desktop` без аргументов показывает в окне входа список подключений с кнопками «Добавить», «Изменить», «Удалить». `connect …` работает как раньше.

| Файл | Что |
|---|---|
| `client/…/ConnectionList.{hpp,cpp}` | Хранение списка и копий сертификатов, без Qt |
| `client/…/UserFiles*` | `userConnectionsFolder()` |
| `client/…/CommandAddress*` | `parsePort`, общий с формой |
| `ui/src/ConnectionForm.{hpp,cpp}` | Форма подключения |
| `ui/src/SessionDialog*`, `Desktop*`, `main.cpp` | Строка списка; рабочее место создаётся при входе |
| `client/tests/ConnectionListTest.cpp`, `ui/tests/ConnectionListWindowTest.cpp`, `DesktopTest.cpp` | Тесты |
| `docs/guide.html`, `docs/architecture.html` | Инструкция, статус, карта кода |

## Проверка

| Где | Итог |
|---|---|
| Ubuntu 26.04, GCC 15, `release` и `asan` | 144/144 |
| Ubuntu 26.04, `tsan` | 41/41 |
| Ubuntu 24.04, GCC 13.3, `release` и `asan` | 144/144 |
| Windows, `windows-debug`, `windows-clang` | по 72/72 |
| Windows, `windows-release` | тесты 72/72, но сам `platform_desktop.exe` не перекомпонован: он был запущен (LNK1104) |
| `clang-format-18` по `client`, `ui`, `server/tests` | чисто |

Снимки списка, пустого списка и формы из Windows просмотрены.

## Не проверено

- Окна на настоящем экране и выбор файла кнопкой «Обзор…».
- CI.
- `platform-modules` не прогонялся: открытые заголовки пакета, пакет и команды сервера не менялись.

## Отклонения

Нет. До 7.11 «Перезапустить» только закрывает программу.
