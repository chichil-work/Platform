# Отчёт: этап 6, подзадача 2 «Опыт: модуль в динамической библиотеке»

Промпт: [prompts/stage-6/02-shared-libraries.md](../../prompts/stage-6/02-shared-libraries.md). Дата: 2026-12-26.

Опыт удался. Модуль загружается по файлу из `.so` и `.dll`, `Record`, исключения и память проходят через границу библиотек. План этапа 6 не меняется.

## 1. Файлы

Платформа:

- `cmake/PlatformLibraries.cmake` — новый: скрытые символы и заголовок экспорта;
- `cmake/PlatformModules.cmake` — части модуля только `SHARED`, `SHARED_CLASS` и `SHARED_HEADER` убраны;
- `cmake/PlatformTesting.cmake` — `platform_test_loads`: тест загружает библиотеку по файлу;
- `CMakeLists.txt` — программы ищут библиотеки в `../lib` от себя;
- `kernel/`, `storage/` — разделяемые библиотеки, макрос экспорта в открытых заголовках;
- `kernel`: новые `DynamicLibrary` (загрузка библиотеки, свой файл для каждой ОС) и `ModuleEntry.hpp` (`PLATFORM_SHARED_MODULE`);
- `storage/include/platform/storage/ModuleEntry.hpp` — точка входа видна из библиотеки;
- `kernel/tests/sample/`, `kernel/tests/DynamicLibraryTest.cpp`, `kernel/tests/CMakeLists.txt`, `storage/tests/CMakeLists.txt`;
- `docs/guide.html` («Новый модуль», «Проверить возврат на прежнюю сборку»), `docs/admin.html` («Клиент на другом компьютере с Windows»), `docs/architecture.html`.

Модули (`modules/`, отдельный коммит):

- `trade/CMakeLists.txt`, `trade/shared/src/TradeModule.cpp`, `trade/server/src/TradeServerModule.cpp` — две библиотеки со своими точками входа;
- `trade/tests/` — `TradeModuleTest.cpp` загружает модуль по файлу, новый `TradeServerModuleTest.cpp`.

## 2. Команды и вывод

Сборка и тесты:

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15 | `release` | 0 | 107 из 107 |
| Ubuntu 26.04, GCC 15 | `asan` | 0 | 107 из 107 |
| Ubuntu 26.04, GCC 15 | `tsan` | 0 | 36 из 36 |
| Ubuntu 24.04, GCC 13.3 | `release` | 0 | 107 из 107 |
| Ubuntu 24.04, GCC 13.3 | `asan` | 0 | 107 из 107 |
| Windows, MSVC | `windows-debug` | 0 | 48 из 48 |
| Windows, MSVC | `windows-release` | 0 | 48 из 48 |
| Windows, Clang | `windows-clang` | 0 | 48 из 48 |

Функции, видимые из библиотек модуля (`nm -DC --defined-only`, `release`, 26.04):

```text
libplatform_trade.so         platform_shared_module_trade
libplatform_trade_server.so  platform_module_entry_trade
```

Вызов `trade::Product::describe()` из чужой библиотеки не компонуется: `undefined reference to platform::trade::Product::describe()`.

Внешний модуль `acme` из каталога вне платформы. Программы собраны с `asan`, база — настоящий PostgreSQL 18:

- `acme` добавил колонку `acme_discount` в `trade_product` и свою таблицу, его обработчик обновления выполнил запрос через `storage::Transaction`;
- ошибка PostgreSQL прошла через библиотеку модуля: модуль поймал её как `StorageError` и бросил дальше, сервер отменил обновление, колонок `acme` в базе не осталось, код возврата 1;
- клиент с `acme` записал скидку 12.5, в базе 12.50. Клиенту без `acme` сервер отказал: «Модули клиента не такие, как на сервере»;
- в журнале сервера сообщений `asan` и `ubsan` нет.

Перенос программ:

- `bin` и `lib`, скопированные в другой каталог, работают, библиотеки берутся из копии;
- клиент, собранный на Ubuntu 24.04, запускается на 26.04;
- клиент Windows, скопированный один, не запускается; с `platform_kernel.dll` и `platform_trade.dll` рядом — запускается.

## 3. Отклонения от задания

Нет.

## 4. Что опыт меняет дальше

- 6.3: загрузка библиотеки по файлу готова (`kernel::DynamicLibrary`), точки входа есть у обеих частей модуля. Осталось взять модули из каталога и проверить паспорт до загрузки. Число `kModuleAbiVersion` заменит ключ сборки.
- 6.3: серверная библиотека модуля сама тянет за собой общую, а библиотека `acme` — ещё и `trade`, если с ней скомпонована. ОС загрузит их раньше, чем сервер прочитает паспорт зависимости, поэтому сначала проверяются паспорта всего набора, потом загружаются библиотеки.
- 6.5: клиент под Windows ищет `.dll` рядом с собой, под Linux — в `../lib`.

## 5. Проблемы и вопросы

- Вопросов нет. D-124 (что видно из библиотек) принято владельцем 2026-12-26.
- Программы больше не один файл. При копировании клиента на другой компьютер нужны и библиотеки, это описано в `docs/admin.html`.
- `libplatform_storage.so` показывает и 17 встроенных символов из заголовков libpqxx. Сервер и модули ими не пользуются.
