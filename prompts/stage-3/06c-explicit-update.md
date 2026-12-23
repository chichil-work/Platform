# Этап 3 · Подзадача 6c — Только явное обновление, логины и CI

## Цель

Таблицы базы меняет только `update-infobase`. Два одновременных сохранения не заводят двух пользователей с одним логином. CI проверяет ещё и сборку `release` и гонки между потоками.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform`. Сборка на Linux, Ubuntu 24.04, GCC 13.
- `server/src/CommandLine.cpp`: `deleted-columns`, `move-column` (даже показ без `--allow-data-loss`) и `add-demo-data` сначала вызывают `manager.update()` и этим перестраивают таблицы. Это противоречит D-072: таблицы меняет только явная команда.
- `InfobaseManager::updateTables(infobase, policy, opening)` с `opening = true` пробно реорганизует базу, откатывает изменения и возвращает состояние `Ready` или `NeedsUpdate`. Так базу проверяют `openAll` и `open`. Блокировка таблиц при этом остаётся за возвращённым подключением.
- `RecordStorage::checkUser` проверяет, что логин не занят, но два одновременных сохранения друг друга не видят (D-077, известное ограничение). `Transaction::lockKey(key)` держит блокировку по ключу до конца транзакции.
- CI (`.github/workflows/`) собирает `debug` и `asan`. Сервер многопоточный, но ThreadSanitizer не запускается.

## Зависимости

Подзадача 3.6b выполнена и закоммичена.

## Решения, под которые написана задача

- **D-072.** Таблицы меняет только администратор явной командой.
- **D-084 (принято).** `deleted-columns`, `move-column` и `add-demo-data` таблицы не реорганизуют. На базе, которой нужно обновление, они печатают её состояние, как `run`, и завершаются с кодом 1.

## Что сделать

1. `InfobaseManager::check(name)` — состояние базы без изменений: `updateTables` с `opening = true`, затем подключение закрывается и отпускает блокировку. Нет такой базы — `StorageError`.
2. `CommandLine.cpp`: три команды вызывают `check` вместо `update`. База `Ready` — работают дальше и печатают то же, что сейчас. Иначе — `printStatus` и код 1. Справку команд поправить, если она обещает реорганизацию.
3. `RecordStorage::save(commit, …)`: если в пакете есть изменение поля `login` у `platform_user`, в самом начале, до блокировки записей, взять `lockKey("platform_user.login")`. Один раз на пакет и раньше записей: иначе два пакета могут ждать друг друга.
4. `CMakePresets.json`: пресет `tsan` (configure, build, test) — `Debug`, `PLATFORM_WARNINGS_AS_ERRORS=ON`, новая опция `PLATFORM_ENABLE_THREAD_SANITIZER=ON`. Опцию добавить туда же, где `PLATFORM_ENABLE_SANITIZERS`; вместе они — ошибка конфигурации.
5. CI: в матрицу добавить `release` и `tsan`. Для `tsan` запускать только тесты сервера и пула: `ctest --preset tsan -R 'InfobaseTest|ConnectionPool|NetworkServer|LoginAttempts' --no-tests=error`.
6. Если TSan сообщает о гонке внутри системных `libpq`, `libssl` или `libprotobuf` — они собраны без него, и это может быть ложным, — добавить точечную строку в `cmake/tsan.supp` с комментарием, почему. Гонку в коде проекта не подавлять, а исправить; если исправление выходит за рамки задачи — описать в отчёте.

## Тесты

- `InfobaseTest.MoveColumnAsksSavesAndOverwrites` дополнить: до `update-infobase` команда `deleted-columns` возвращает 1, печатает «нужно обновление», а колонка `price` остаётся на месте.
- `InstalledModules`-тест демо-данных поправить, если он полагался на неявное обновление.
- `RecordStorageTest.OnlyOneOfSimultaneousLoginsWins` (`storage/tests/RecordStorageTest.cpp`): два подключения сохраняют двух новых пользователей с логином `ivan` одновременно; один сохранён, второй получает `ValidationFailed` с путём `login`. Образец — `OnlyOneOfSimultaneousSavesWins`.

Тестов станет 194.

## Ограничения

- Имена: классы — `PascalCase`, функции и переменные — `camelCase`, приватные поля — `camelCase_`, константы — `kPascalCase`.
- SQL — только в `storage/src/postgres/` и в обработчиках обновлений (D-059).
- Тексты состояний базы не менять.
- Не выполняй `git commit`, `git push` и не меняй настройки git.

## Не трогать

`CLAUDE.md`, `docs/`, `prompts/`, `.vscode/`, файлы `.proto`.

## Критерии приёмки

```bash
find kernel protocol storage modules server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan -R 'InfobaseTest|ConnectionPool|NetworkServer|LoginAttempts'
```

- Сборка без предупреждений, все тесты проходят, формат без замечаний.
- В `CommandLine.cpp` метод `manager.update` вызывает только команда `update-infobase`.

## Отчёт

1. **Файлы** — созданные и изменённые.
2. **Команды и вывод** — последние строки, для `tsan` — все сообщения о гонках.
3. **Тесты** — какой тест закрывает какой пункт, сколько было и стало.
4. **Отклонения от задания** — или «нет».
5. **Проблемы и вопросы.**
