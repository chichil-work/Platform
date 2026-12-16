# Этап 1 · Подзадача 07 — Сериализация в Protobuf

## Цель

Добавить библиотеку `protocol`, которая превращает `RecordSnapshot` и `ChangeSet` в байты Protobuf и обратно. Через неё клиент и сервер будут обмениваться записями.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, позже добавится Windows (MSVC).
- `kernel/` — общая библиотека `platform_kernel` (алиас `platform::kernel`), она линкуется и в клиент, и в сервер. **В ней не должно быть зависимостей от БД, сети, UI и сторонних библиотек**: только стандартная библиотека C++.
- Публичные заголовки: `kernel/include/platform/kernel/*.hpp`, реализация: `kernel/src/*.cpp`, тесты: `kernel/tests/*.cpp` (GoogleTest, цель `platform_kernel_tests`). Новые файлы явно добавляй в `kernel/CMakeLists.txt` и `kernel/tests/CMakeLists.txt`.
- Пространство имён — `platform::kernel`.

- Kernel не зависит от сторонних библиотек, поэтому Protobuf живёт в **отдельной** библиотеке `protocol/` (`platform_protocol`, алиас `platform::protocol`). Она зависит от `platform::kernel`, но не наоборот.
- Набор полей записи зависит от установленных модулей. Поэтому сообщения универсальные, «имя поля → значение»: новый Record не требует правки `.proto`.
- Байты приходят от клиента, которому нельзя доверять: битые данные не должны приводить к падению.

## Зависимости

- Подзадачи 01–06 выполнены: есть `Value`, `RecordSnapshot`, `ChangeSet`.
- Пакеты `protobuf-compiler` и `libprotobuf-dev` (Ubuntu 24.04). Если их нет, остановись и напиши об этом в отчёте.

## Решения, под которые написана задача

- Формат передачи — Protobuf (D-022).
- Зависимости подключаются через `find_package` (D-009). Скачивание Protobuf через `FetchContent` не делать.

## Что сделать

### Структура

```
protocol/
├── CMakeLists.txt
├── proto/platform/protocol/records.proto
├── include/platform/protocol/RecordCodec.hpp
├── src/RecordCodec.cpp
└── tests/
    ├── CMakeLists.txt
    └── RecordCodecTest.cpp
```

### `records.proto`

`syntax = "proto3"`, пакет `platform.protocol.v1`. Сообщения повторяют структуры Kernel: `FieldValue`, `RowSnapshot`, `TablePartSnapshot`, `RecordSnapshot`, `RowChange`, `TablePartChange`, `ChangeSet`.

- `Value` — `oneof` с вариантами: пустое, `bool`, `sint64`, `DecimalValue { sint64 coefficient; uint32 scale; }`, `string`, дата как `sint32` дней от 1970-01-01, дата-время как `sint64` микросекунд от 1970 года, UUID как `bytes` из 16 байт.
- Необязательное `deleted` — `optional bool`. Порядок строк — вложенное сообщение `RowOrder { repeated bytes row_ids; }`, чтобы отличать «порядок не менялся» от «строк не осталось».
- В enum вида изменения строки нулевое значение — `ROW_CHANGE_KIND_UNSPECIFIED`.
- В начале файла комментарий: номера полей никогда не меняются и не используются повторно.

### CMake

- `find_package(Protobuf REQUIRED)`.
- Сгенерированный код — отдельная статическая библиотека `platform_protocol_proto`. К ней **не** применять `platform_set_warnings`: это не наш код. Каталог сгенерированных заголовков подключать как `SYSTEM`.
- `platform_protocol` линкуется с `platform::kernel` (`PUBLIC`) и с `platform_protocol_proto` (`PRIVATE`). Типы Protobuf не должны появляться в публичном заголовке.
- К `platform_protocol` применить `platform_set_warnings` и `platform_enable_sanitizers`, тесты добавить через `platform_add_test` (цель `platform_protocol_tests`).
- В корневом `CMakeLists.txt` добавить `add_subdirectory(protocol)` сразу после `kernel`.

### `RecordCodec.hpp`

```cpp
namespace platform::protocol {

class ProtocolError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

inline constexpr std::size_t kMaxMessageBytes = 16 * 1024 * 1024;

std::string encode(const kernel::RecordSnapshot& snapshot);
std::string encode(const kernel::ChangeSet& changes);

kernel::RecordSnapshot decodeRecordSnapshot(std::string_view bytes);
kernel::ChangeSet decodeChangeSet(std::string_view bytes);

} // namespace platform::protocol
```

`decode...` бросает `ProtocolError`, если: сообщение больше `kMaxMessageBytes`, байты не разбираются, вариант `Value` не задан, UUID не из 16 байт, число или дата вне границ `Decimal`, `Date` и `DateTime`, вид изменения строки неизвестен. Исключения `KernelError` наружу не выпускать: превращать в `ProtocolError`. `encode` бросает `ProtocolError`, если результат больше `kMaxMessageBytes`.

Существование полей и соответствие типам здесь не проверяется: это делают `Record::fromSnapshot` и `Record::applyChanges`.

### Остальные файлы

- `.github/workflows/ci.yml`: в задаче `build` добавить в список пакетов `protobuf-compiler libprotobuf-dev`; в проверке формата добавить каталог `protocol` в команду `find`.
- `.clang-tidy`: добавить `protocol` в `HeaderFilterRegex`.
- `README.md`: добавить пакеты в требования и каталог `protocol` в команды `find`.

## Тесты

`RecordCodecTest.cpp`:

1. `RecordSnapshot` со всеми типами значений, включая кириллицу, отрицательные числа и дату до 1970 года, и с табличной частью — туда и обратно без изменений.
2. `ChangeSet` со всеми видами изменений строк, очищенным полем, `deleted` и `order` — туда и обратно без изменений.
3. Отсутствие `deleted` и `order` отличается от `false` и пустого порядка.
4. Сквозной сценарий: клиент меняет запись, `encode`, `decodeChangeSet`, сервер делает `applyChanges` — снимки совпадают. Схему собери в тесте через `SchemaBuilder`.
5. Мусорные байты, обрезанное сообщение, слишком большое сообщение, UUID из 15 байт, неизвестный вид изменения — `ProtocolError`. Неверные сообщения собирай через сгенерированные классы: тесту можно линковаться с `platform_protocol_proto`.
6. Изменение одного поля кодируется короче полного снимка записи с 20 заполненными полями.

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
find kernel protocol server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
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
