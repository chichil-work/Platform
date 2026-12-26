# Отчёт: этап 6, подзадача 1 «Отдельный репозиторий модулей»

Промпт: [prompts/stage-6/01-modules-repository.md](../../prompts/stage-6/01-modules-repository.md). Дата: 2026-12-26.

Файлы готовы и проверены. Каталог `modules/` пока обычный: в сабмодуль его превращает владелец (раздел 5).

## 1. Файлы

- `server/tests/TradeUpgradeTest.cpp` → `modules/trade/tests/TradeUpgradeTest.cpp`, содержимое не менялось;
- `modules/trade/tests/CMakeLists.txt` — программа `platform_trade_server_tests`, только когда собирается сервер;
- `server/tests/CMakeLists.txt` — без этого теста и без `platform::trade`;
- новые `modules/.gitattributes` и `modules/README.md`;
- `CMakeLists.txt` — понятная ошибка, если `modules/` пуст;
- `.github/workflows/ci.yml` — сабмодуль во всех трёх заданиях, токен `MODULES_TOKEN`, если он задан;
- `README.md`, `docs/guide.html` (раздел «Репозиторий модулей», клонирование, порядок коммитов, три частые ошибки), `docs/architecture.html`;
- `.vscode/launch.json` — отладка `platform_trade_server_tests`.

## 2. Команды и вывод

| Где | Сборки | Предупреждений | Тесты |
|---|---|---|---|
| Стенд, Ubuntu 26.04, GCC 15 | `release`, `asan` | 0 | 104 из 104 в каждой |
| Стенд, Ubuntu 26.04, GCC 15 | `tsan` | 0 | 36 из 36, перенесённый тест среди них |
| Стенд, Ubuntu 24.04, GCC 13.3 | `release`, `asan` | 0 | 104 из 104 в каждой |
| Windows 11, MSVC и Clang | `windows-debug`, `windows-clang` | 0 | 46 из 46 в каждой, `platform_trade_server_tests` не собирается |

Формат проверен `clang-format` 18.

Вынос отрепетирован на стенде на копии этих файлов с временными репозиториями, git 2.53: история `modules/` выделена и совпала с каталогом, каталог заменён сабмодулем, свежий клон с `--recurse-submodules` собран в `release`, 104 теста из 104. Клон без модулей останавливается так:

```
CMake Error at CMakeLists.txt:14 (message):
  Каталог modules пуст: это отдельный
  репозиторий, подключённый сабмодулем.
  Выполните git submodule update --init
```

## 3. Отклонения от задания

Нет. Дополнительно в `docs/guide.html` команда `git push origin dev` заменена на `git push`: удалённый репозиторий у владельца называется иначе.

## 4. Проблемы и вопросы

- Не проверено: CI на GitHub и чтение закрытого репозитория по токену. Это видно только после push владельца.
- `windows-release` не собирался: код программ не менялся.

## 5. Шаги владельца

Команды — в промпте, шаг 5. Порядок: коммит этих файлов и зелёный CI → история модулей в новый репозиторий → замена каталога сабмодулем → токен, если репозиторий закрытый → push и зелёный CI.
