# Отчёт: этап 4, подзадача 1 «Перенос правок на новую версию»

Промпт: [prompts/stage-4/01-carry-edits.md](../../prompts/stage-4/01-carry-edits.md). Дата: 2026-12-24.

## 1. Файлы

Созданы:

- `kernel/include/platform/kernel/RecordEdits.hpp` — `RecordEditKind`, `RecordEdit`, `compareEdits`, `applyEdits`;
- `kernel/src/RecordEdits.cpp`;
- `kernel/tests/RecordEditsTest.cpp`.

Изменены:

- `kernel/CMakeLists.txt`, `kernel/tests/CMakeLists.txt` — новые файлы;
- `protocol/proto/platform/protocol/server_info.proto`, `server/src/network/Session.cpp`,
  `storage/include/platform/storage/ServerModule.hpp` — номер этапа в комментарии, 5 → 6.

## 2. Команды и вывод

Ничего не собиралось и не запускалось, `clang-format` не проверялся: это делает владелец.

## 3. Тесты

Было 134, стало 140. PostgreSQL новым тестам не нужен.

| Тест | Что проверяет |
|---|---|
| `DifferentFieldsDoNotClash` | Разные поля и пометка удаления переносятся без вопросов |
| `SameFieldClashes` | Одно поле изменили обе стороны: по-разному и одинаково; применение части правок |
| `RowEditsAreCarriedOver` | Правка, добавление и удаление строк |
| `RowClashes` | Строку правил один, а удалил другой — в обе стороны |
| `RowOrderIsMineUnlessServerChangedIt` | Порядок строк |
| `RejectsMismatchedInput` | Неподходящие снимки, изменения и правки |

## 4. Отклонения от задания

Нет.

## 5. Проблемы и вопросы

Нет.
