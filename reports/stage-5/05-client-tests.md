# Отчёт: этап 5, подзадача 5 «Тесты клиента без сервера»

Промпт: [prompts/stage-5/05-client-tests.md](../../prompts/stage-5/05-client-tests.md). Дата: 2026-12-26.

## 1. Файлы

Созданные, `client/tests/`:

- `CMakeLists.txt` — программа `platform_client_tests`;
- `StubServer.hpp` — заглушка сервера: молчит, закрывает соединение или отвечает отказом;
- `AsyncConnectionTest.cpp`, `ConsoleInputTest.cpp` — тесты, перенесённые из `server/tests`.

Перенесённые из `server/tests` в `client/tests`: `DraftsTest.cpp`, `TestCertificate.hpp`, `TestFolder.hpp`.

Изменённые:

- `client/CMakeLists.txt`, `server/tests/CMakeLists.txt`;
- `server/tests/AsyncConnectionTest.cpp` — остался `AsyncClientWorks`, ему нужна база;
- `server/tests/ConsoleClientTest.cpp`, `WorkspaceTest.cpp`, `NetworkServerTest.cpp`, `CommandLineTest.cpp`, `RunningServer.hpp` — убрано перенесённое, новое пространство имён заготовок.

Код клиента и сервера не менялся.

| Тест | Что с ним |
|---|---|
| `AsyncConnection.ReportsLostServer` | перенесён, добавлен обрыв посреди запроса |
| `AsyncConnection.DestroyedConnectionIsSilent` | перенесён |
| `AsyncConnection.RefusesOtherVersion` | новый: отказ клиенту другой версии не проверял ни один тест |
| `ConsoleInput.ParsesList` | перенесён, схема своя, без модуля `trade` |
| `Drafts.FollowSchemaChanges` | перенесён без изменений |
| `Drafts.FilesPassToNextProgram` | новый: шифрование, блокировка каталога, переход черновиков к следующей программе, повреждённый файл. Проверка шифрования убрана из `WorkspaceKeepsDrafts` |

## 2. Команды и вывод

| Где | Сборки | Предупреждений | Тесты |
|---|---|---|---|
| Стенд, Ubuntu 26.04, GCC 13 и 15 | `release`, `asan` | 0 | 104 из 104 в каждой |
| Стенд, GCC 15 | `tsan` | 0 | 36 из 36, только сеть, базы и потоки |
| Windows 11, MSVC 19.52 | `windows-debug`, `windows-release` | 0 | 46 из 46 в каждой |
| Windows 11, Clang 22.1.3 | `windows-clang` | 0 | 46 из 46 |

- `platform_client_tests` без `PLATFORM_TEST_POSTGRES`: 6 из 6 на обеих ОС. Повторы подряд: 8 под `asan`, 5 под `tsan`, 8 под Windows — сбоев нет.
- На копии кода без проверки версии и без блокировки каталога оба новых теста падают.
- `clang-format` 18 замечаний не выдал.

Не проверено: Ubuntu 24.04 и CI.

## 3. Отклонения от задания

Отказ клиенту другой версии — отдельный тест, а не часть `ReportsLostServer`: связь при нём не теряется.

## 4. Проблемы и вопросы

Нет.
