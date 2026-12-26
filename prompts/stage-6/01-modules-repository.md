# Этап 6 · Подзадача 1 — Отдельный репозиторий модулей

## Цель

Каталог `modules/` становится отдельным репозиторием `platform-modules` и входит в платформу сабмодулем на том же месте. Сборка, поведение программ и набор тестов не меняются.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень репозитория — каталог `Platform`.
- `modules/` — прикладные модули. Сейчас там один, `trade` (демо-торговля): `shared/` — описания Record для клиента и сервера, `server/` — обновления и демо-данные, `tests/`. `modules/CMakeLists.txt` сам подключает каждый подкаталог со своим `CMakeLists.txt`.
- Корневой `CMakeLists.txt` подключает каталоги по порядку: `kernel`, `protocol`, `storage`, `modules`, `server`, `client`. Модули пользуются функциями CMake платформы (`platform_add_module`, `platform_add_test` и другими), поэтому отдельно от неё пока не собираются. Это изменится в 6.7.
- Тесты сервера собираются с целью `platform::trade` ради одного файла: `server/tests/TradeUpgradeTest.cpp`. Только он использует классы торговли (`Product`, `Receipt`, …). Остальные тесты сервера обращаются к таблицам и демо-данным `trade` по именам, через `installedModules()`. Они остаются на месте до 6.3.
- `TradeUpgradeTest.cpp` использует `server/tests/InfobaseTest.hpp`, а тот — `storage/tests/TestDatabase.hpp`.
- CI — `.github/workflows/ci.yml`, три задания (`build`, `windows`, `format`), в каждом шаг `actions/checkout@v5`. Сабмодули он сейчас не получает.
- У владельца удалённый репозиторий платформы называется `or`, рабочая ветка — `dev`.

## Зависимости

Этап 5 завершён. Для шагов владельца нужен пустой репозиторий `platform-modules` рядом с репозиторием платформы, в той же учётной записи GitHub.

## Решения, под которые написана задача

- **D-101.** `modules/` — отдельный репозиторий, в платформу входит сабмодулем на том же месте.
- **D-114.** История переезжает вместе с файлами (`git subtree split`). Адрес сабмодуля относительный. Тест обновления торговли переходит к модулю `trade`. Своего CI у репозитория модулей пока нет: его проверяет CI платформы. Правка на стыке — сначала push в модулях, потом в платформе.
- **D-098.** Одно правило — один тест. Новых тестов здесь нет.

## Что сделать

Сначала меняются файлы (шаги 1–3), пока `modules/` ещё обычный каталог. Каталог превращает в сабмодуль владелец (шаг 5), когда всё проверено.

### Шаг 1. Тест обновления торговли

- Перенести `server/tests/TradeUpgradeTest.cpp` в `modules/trade/tests/TradeUpgradeTest.cpp`. Содержимое, имя и группа теста (`InfobaseTest.TradeUpgradeAndRollbackKeepDataAndHistory`) не меняются: по слову `InfobaseTest` его находит фильтр пресета `tsan`.
- `server/tests/CMakeLists.txt`: убрать `TradeUpgradeTest.cpp` и `platform::trade`.
- `modules/trade/tests/CMakeLists.txt`: после `platform_trade_tests` добавить

  ```cmake
  # Обновление базы с прежней версии модуля: нужны сервер и PostgreSQL.
  if(PLATFORM_BUILD_SERVER)
      platform_add_test(
          NAME platform_trade_server_tests
          SOURCES
              TradeUpgradeTest.cpp
          LIBS
              platform::server_core
              platform::trade
      )
      # InfobaseTest.hpp и TestDatabase.hpp: временные базы для тестов.
      target_include_directories(platform_trade_server_tests PRIVATE
          "${PROJECT_SOURCE_DIR}/server/tests"
          "${PROJECT_SOURCE_DIR}/storage/tests"
      )
  endif()
  ```

  Каталог `server` подключается позже `modules`, но это не мешает: цели с `::` в имени CMake ищет после чтения всех файлов.

### Шаг 2. Файлы для жизни отдельным репозиторием

- `modules/.gitattributes` — как в корне платформы: на сабмодуль корневой файл не действует, и под Windows концы строк стали бы CRLF.

  ```
  # Концы строк - LF на любой ОС, что бы ни стояло в настройках git.
  * text=auto eol=lf
  ```

- `modules/README.md`, коротко: что здесь лежит; модули собираются только вместе с платформой, куда репозиторий входит сабмодулем `modules/`; новый модуль — новый подкаталог, инструкция в `docs/guide.html` платформы; правила стиля — те же, что у платформы.
- Корневой `CMakeLists.txt`, сразу после `project(...)`: если нет `modules/CMakeLists.txt`, остановиться с понятной ошибкой.

  ```cmake
  if(NOT EXISTS "${CMAKE_SOURCE_DIR}/modules/CMakeLists.txt")
      message(FATAL_ERROR
          "Каталог modules пуст: это отдельный репозиторий, подключённый сабмодулем. "
          "Выполните git submodule update --init")
  endif()
  ```

### Шаг 3. CI

Во всех трёх заданиях `.github/workflows/ci.yml`:

```yaml
      - uses: actions/checkout@v5
        with:
          submodules: true
          # Закрытый репозиторий модулей обычный токен задания не читает.
          token: ${{ secrets.MODULES_TOKEN || github.token }}
```

Пока секрета `MODULES_TOKEN` нет, берётся обычный токен, поэтому для открытого репозитория ничего настраивать не нужно. Пока `modules/` — обычный каталог, `submodules: true` ничего не меняет.

### Шаг 4. Документация (делает архитектор)

- `docs/guide.html`:
  - «Подготовка машины» — клонирование: `git clone --recurse-submodules …`; для уже склонированного — `git submodule update --init`;
  - новый раздел «Репозиторий модулей»: настройки git, правка только модулей, правка в обоих репозиториях, получение чужих изменений, частые ошибки (ниже);
  - «Перед коммитом» — порядок: сначала `modules`, потом платформа;
  - «Изменить Record» — вместо `git restore modules/trade/…` команда `git -C modules restore trade/…`;
  - «Если что-то не так» — «Каталог modules пуст».
- `README.md` — клонирование с сабмодулем.
- `docs/architecture.html` — `modules/` в «Структуре монорепозитория», статус 6.1, история изменений.
- `.vscode/launch.json` — отладка `platform_trade_server_tests`.

### Шаг 5. Превращение в сабмодуль (делает владелец)

Исполнитель git не запускает. Он кладёт эти команды в отчёт, а архитектор — в ответ владельцу. Порядок проверен на пустых репозиториях, git 2.53.

1. Закоммитить шаги 1–4 в `dev`, отправить, дождаться зелёного CI. До этого дальше не идти.
2. Выделить историю каталога в отдельную ветку и сверить её с каталогом. Вторая команда ничего не печатает:

   ```bash
   git subtree split --prefix=modules -b modules-history
   git diff --stat HEAD:modules modules-history
   ```

3. Отправить её в новый репозиторий и убедиться на GitHub, что файлы и история там. `УЧЁТНАЯ_ЗАПИСЬ` — та же, что у платформы:

   ```bash
   git push git@github.com:УЧЁТНАЯ_ЗАПИСЬ/platform-modules.git modules-history:main
   ```

4. Заменить каталог сабмодулем. `git status` перед этим должен быть чистым:

   ```bash
   git rm -r modules
   git submodule add -b main ../platform-modules.git modules
   git commit -m "Модули в отдельном репозитории"
   ```

   Относительный адрес git считает от удалённого репозитория текущей ветки, то есть от `or`. Если после `git rm` каталог `modules` остался, в нём лежат файлы вне git: посмотреть их и убрать, прежде чем добавлять сабмодуль.

5. Настроить git в этой копии. Первая строка — `pull` и `switch` сами обновляют `modules`. Вторая — платформу нельзя отправить раньше модулей:

   ```bash
   git config submodule.recurse true
   git config push.recurseSubmodules check
   ```

6. Если репозиторий закрытый: на GitHub создать fine-grained token с правом Contents: Read-only на оба репозитория и записать его в секреты репозитория платформы под именем `MODULES_TOKEN` (Settings → Secrets and variables → Actions). Значение токена никому не присылать. Срок действия записать: когда он выйдет, CI остановится на шаге checkout.
7. `git push or dev`, дождаться зелёного CI.
8. Проверить с нуля, в другом каталоге:

   ```bash
   git clone --recurse-submodules -b dev АДРЕС_ПЛАТФОРМЫ /tmp/platform-check
   cd /tmp/platform-check
   cmake --preset release && cmake --build --preset release && ctest --preset release
   ```

9. Удалить временную ветку: `git branch -D modules-history`.

**Что важно знать и записать в руководство:**

- Ветку `main` платформы обновлять через `git push or dev:main` или pull request. Переключиться на неё командой `git switch main` не выйдет, пока в ней `modules/` — обычный каталог: git откажет, файлы не пострадают.
- После `git pull` или `git switch` сабмодуль стоит на коммите, а не на ветке. Перед правкой модулей: `git -C modules switch main`, затем `git -C modules pull`.
- Правка модулей — два коммита: `git -C modules commit`, `git -C modules push`, потом в платформе `git add modules`, коммит и push.
- Если отправить платформу раньше модулей, git откажет. Сообщение при этом невнятное: `fatal: remote 'or' not configured`, `process for submodule 'modules' failed`. Оно значит «сначала `git -C modules push`».

## Тесты

Новых нет. Общее число тестов не меняется: один переехал из `platform_server_tests` в `platform_trade_server_tests`.

## Ограничения

- Модули остаются статическими библиотеками, `kModuleAbiVersion` не трогать: это 6.2 и 6.3.
- Предупреждений при сборке нет, формат — clang-format 18.
- git не запускать, коммиты и репозитории — за владельцем.

## Не трогать

Код `modules/trade/shared` и `modules/trade/server`, остальные тесты сервера, `kernel`, `protocol`, `storage`, `client`, `cmake`. Исполнитель не меняет `docs/`, `prompts/`, `.vscode/`, `CLAUDE.md`.

## Критерии приёмки

- [ ] `grep -rn "platform/trade" server client` ничего не находит, `platform::trade` в `server/tests/CMakeLists.txt` нет.
- [ ] Ubuntu 26.04 (GCC 15) и 24.04 (GCC 13): `release` и `asan` без предупреждений, все тесты проходят, их столько же, сколько до задачи (104). На 26.04 `tsan` — 36 тестов, среди них `TradeUpgradeAndRollbackKeepDataAndHistory`.
- [ ] Windows, `windows-debug` и `windows-clang`: 46 тестов, `platform_trade_server_tests` там не собирается.
- [ ] Сборка с пустым `modules/` (на копии исходников) останавливается с текстом «Каталог modules пуст…».
- [ ] `clang-format-18 --dry-run --Werror` ничего не выводит.
- [ ] У владельца: CI зелёный до и после замены каталога сабмодулем, свежий клон собирается, в `platform-modules` видна прежняя история.

## Отчёт

`reports/stage-6/01-modules-repository.md`: файлы, команды и вывод, отклонения от задания, проблемы и вопросы. Если сборка и тесты не запускались, так и написать.
