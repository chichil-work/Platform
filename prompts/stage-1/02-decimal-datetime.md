# Этап 1 · Подзадача 02 — Decimal и DateTime

## Цель

Добавить точное десятичное число для денег и количеств и момент времени в UTC. `double` для денег использовать нельзя: он теряет копейки.

## Контекст

- Проект — платформа автоматизации бизнес-процессов на C++20: сервер, толстый клиент, PostgreSQL доступен только серверу. Корень — каталог `Platform` (текущий рабочий каталог). Сборка на Linux, позже добавится Windows (MSVC).
- `kernel/` — общая библиотека `platform_kernel` (алиас `platform::kernel`), она линкуется и в клиент, и в сервер. **В ней не должно быть зависимостей от БД, сети, UI и сторонних библиотек**: только стандартная библиотека C++.
- Публичные заголовки: `kernel/include/platform/kernel/*.hpp`, реализация: `kernel/src/*.cpp`, тесты: `kernel/tests/*.cpp` (GoogleTest, цель `platform_kernel_tests`). Новые файлы явно добавляй в `kernel/CMakeLists.txt` и `kernel/tests/CMakeLists.txt`.
- Пространство имён — `platform::kernel`.

- Значения этих типов позже попадут в колонки PostgreSQL `NUMERIC` и `TIMESTAMPTZ`.

## Зависимости

Подзадача 01 выполнена: есть `KernelError`.

## Что сделать

### `Decimal.hpp`, `Decimal.cpp`

Число = `coefficient / 10^scale`. Всего не больше 18 значащих цифр: `|coefficient| < 10^18`, `scale` от 0 до 18.

```cpp
class Decimal {
public:
    static constexpr int kMaxDigits = 18;

    constexpr Decimal() noexcept = default;                          // 0
    explicit Decimal(std::int64_t coefficient, int scale = 0);       // KernelError вне границ

    static std::optional<Decimal> parse(std::string_view text) noexcept;

    std::int64_t coefficient() const noexcept;
    int scale() const noexcept;
    std::string toString() const;

    Decimal rounded(int scale) const;

    friend bool operator==(const Decimal& a, const Decimal& b) noexcept;
    friend std::strong_ordering operator<=>(const Decimal& a, const Decimal& b) noexcept;
    friend Decimal operator+(const Decimal& a, const Decimal& b);
    friend Decimal operator-(const Decimal& a, const Decimal& b);
    Decimal operator-() const;
};
```

- Сравнение — по значению: `1.5 == 1.50`. Делать без переполнения: сравнить целые части, затем дробные, приведённые к 18 знакам (остаток, умноженный на `10^(18 - scale)`, всегда помещается в `int64_t`).
- Сложение и вычитание: масштаб результата — больший из двух. Если результат или приведение к общему масштабу не помещается в 18 цифр — `KernelError`. Переполнения `int64_t` (неопределённого поведения) быть не должно.
- `rounded(scale)`: половина округляется от нуля (`2.5 → 3`, `-2.5 → -3`). При увеличении масштаба дописывает нули; если не помещается — `KernelError`.
- `toString()` сохраняет масштаб: `Decimal(150, 2)` → `1.50`, `Decimal(-5, 2)` → `-0.05`.
- `parse()`: необязательный `-`, цифры, необязательно точка и цифры после неё. Не принимает `+`, пробелы, запятую, экспоненту, `.5`, `5.`. Ведущие нули допустимы и в лимит 18 цифр не входят. Не помещается — `nullopt`.
- Умножения и деления пока нет. Не добавляй их: они появятся вместе с правилами округления для учёта.

### `DateTime.hpp`, `DateTime.cpp`

Момент времени в UTC с точностью до микросекунд, годы 0001–9999.

```cpp
class DateTime {
public:
    using TimePoint = std::chrono::sys_time<std::chrono::microseconds>;

    constexpr DateTime() noexcept = default;             // 1970-01-01T00:00:00.000000Z
    explicit DateTime(TimePoint value);                  // KernelError, если год вне 0001–9999

    static DateTime now();
    static std::optional<DateTime> parse(std::string_view text) noexcept;

    TimePoint timePoint() const noexcept;
    std::string toString() const;                        // 2026-12-16T10:20:30.123456Z

    friend auto operator<=>(const DateTime&, const DateTime&) = default;
};
```

- `toString()` всегда пишет 6 знаков после точки и `Z`.
- `parse()` принимает `YYYY-MM-DDTHH:MM:SS`, необязательно точку и от 1 до 6 цифр, в конце обязательно `Z`. Несуществующие даты (30 февраля) и секунда 60 — `nullopt`.
- `std::chrono::parse` и `std::format` не использовать: их нет в поддерживаемых старых компиляторах. Календарь — через `std::chrono::year_month_day`.

## Тесты

`DecimalTest.cpp`:

1. `parse` и `toString` туда и обратно: `0`, `1.50`, `-0.05`, `999999999999999999`; `-0` становится `0`.
2. Все неверные формы из описания `parse` — `nullopt`; 19 значащих цифр — `nullopt`.
3. `1.5 == 1.50`; `-1.5 < -1.4`; сравнение `999999999999999999` с `0.000000000000000001`.
4. `0.1 + 0.2 == 0.3`; вычитание с разными масштабами; переполнение — `KernelError`.
5. Округление `2.5`, `-2.5`, `2.4`, `1.005` до 2 знаков и увеличение масштаба.
6. Конструктор вне границ — `KernelError`.

`DateTimeTest.cpp`:

1. `parse` и `toString` туда и обратно; дробь из 1–6 цифр читается верно (`.5` — это 500000 мкс).
2. Время до 1970 года, 29 февраля високосного года, границы 0001 и 9999.
3. Нет `Z`, смещение `+03:00`, 30 февраля, час 24, 7 цифр дроби — `nullopt`.
4. Сравнение двух моментов.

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
find kernel server client \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run --Werror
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
