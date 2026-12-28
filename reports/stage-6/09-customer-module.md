# Отчёт: этап 6, подзадача 9 «Модуль заказчика»

Промпт: [prompts/stage-6/09-customer-module.md](../../prompts/stage-6/09-customer-module.md). Дата: 2026-12-28.

Модуль `acme` добавляет в товар скидку не больше 20 %. Он собирается с пакетом платформы и поставленным модулем `trade`, без исходников того и другого.

## 1. Файлы

Платформа:

- `cmake/PlatformModules.cmake`: `platform_find_module`, установка открытых заголовков в `include/modules/ИМЯ`, найденный модуль в `built_with` паспорта;
- `package/PlatformConfig.cmake.in`, `package/README.md` (раздел «Дополнить чужой модуль»), `package/CheckPackage.cmake`;
- `docs/architecture.html`, `docs/guide.html`.

`platform-modules`:

- `examples/acme` — сам модуль, его тесты и инструкция `README.md`;
- `examples/CMakeLists.txt`, `examples/CheckExample.cmake` — тест `Examples.Acme`;
- `CMakeLists.txt` (комментарий), `README.md`;
- `.vscode/tasks.json` — задача `Example acme: install`, `Lint: clang-tidy` без `examples`.

Код платформы на C++ и модуль `trade` не менялись.

## 2. Команды и вывод

Платформа:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15 | `release`, `asan` | 0 | 115 из 115 |
| Ubuntu 24.04, GCC 13.3 | `release`, `asan` | 0 | 115 из 115 |
| Windows, MSVC | `windows-release`, `windows-debug` | 0 | 53 из 53 |
| Windows, Clang | `windows-clang` | 0 | 53 из 53 |

Модули с пакетами из этих же сборок. `Examples.Acme` внутри собирает `acme` с `-Werror` и запускает его тесты: на Ubuntu 2 из 2, в Windows 1 из 1.

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04 | `release`, `asan` | 0 | 5 из 5 |
| Ubuntu 24.04 | `release`, `asan` | 0 | 5 из 5 |
| Windows, MSVC | `windows-release`, `windows-debug` | 0 | 2 из 2 |

Формат чистый в обоих репозиториях.

Критерии приёмки:

| Критерий | Чем проверен |
|---|---|
| Собран по инструкции, без исходников | `Examples.Acme` на обеих ОС. На Ubuntu 26.04 ещё и вручную: пакет распакован в пустой каталог, `acme` скопирован отдельно, команды — из его `README.md` |
| Скидку 25 % отклоняет клиент | Настоящий клиент: «acme_discount: Скидка должна быть от 0 до 20 %», со скидкой 20 сохранено |
| Скидку 25 % отклоняет сервер | `AcmeServer.RejectsLargeDiscount`: `RecordStorage::save` без клиента |
| «acme 1.0.0: годен»; с другими заголовками `trade` — негоден | `Examples.Acme`; вручную: «собран с другими заголовками модуля trade» |
| В базе без `acme` колонки нет | Вручную, две базы на одном сервере: «Нет поля acme_discount», колонки в таблице нет |

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- `tsan` не запускался: код платформы на C++ не менялся. `clang-tidy` на коде `acme` не запускался.
- В Windows настоящий клиент с `acme` вручную не проверялся, только тесты.
- Модули, поставленные до 6.9, лежат без заголовков. Их нужно поставить заново, иначе `platform_find_module` остановит сборку и скажет об этом. Пересобирать их ради этого не обязательно: ключ сборки прежний, но конфигурацию CMake надо запустить с новым пакетом.
- Готового архива `trade` для внешнего разработчика пока нет, он появится в 6.11. До этого `trade` ставят из репозитория модулей.
