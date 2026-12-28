# Отчёт: этап 6, подзадача 11 «Поставка»

Промпт: [prompts/stage-6/11-delivery.md](../../prompts/stage-6/11-delivery.md). Дата: 2026-12-28.

Поставка — каталог с сервером, клиентами под Linux и Windows и модулями. Сервер проверяет её при запуске, сообщает клиенту список его файлов и отдаёт сами файлы. Архивы собирает CI обоих репозиториев.

## 1. Файлы

- `passport`: хеши файлов в `FileHash.*`, каталог программы — `programRoot()`;
- `protocol`: `delivery.proto`, поля 36 и 37 в `Envelope`. Версия протокола прежняя, 5;
- `server`: новые `Delivery.*`; команда `check-delivery`, поставка в `run`, `status`, журнале и копии — `CommandLine.*`, `ServerProcess.*`, `BackupFile.*`; скачивание до входа — `network/Session.*`;
- `client`: новые `OwnFiles.*`, сверка своих файлов с поставкой в `Requests.*`, `ServerConnection::readFilePart`;
- `cmake/BuildDelivery.cmake`, `cmake/PackModules.cmake`, `package/DeliveryReadme.md`: они есть и в пакете платформы;
- CI платформы: `.github/scripts/build-deliveries.sh`;
- `platform-modules`: `pack-modules.sh`, `publish-modules.sh`, `check-module-tag.sh`, задание `publish` и метки вида `trade-v2.0.0`.

Новые тесты: `Delivery.ListsFilesOfClients`, `Delivery.NamesDamagedFiles`, `InfobaseTest.ClientDownloadsDelivery`, `InfobaseTest.ServerShowsDelivery`, `OwnFiles.NamesFirstDifferentFile`. Дополнен `Package.BuildsModule`: собирает поставку из пакета и портит в ней файл.

## 2. Команды и вывод

| Где | Пресет | Предупреждений | Тесты |
|---|---|---|---|
| Ubuntu 26.04, GCC 15 | `release`, `asan` | 0 | 122 из 122 |
| Ubuntu 26.04, GCC 15 | `tsan` | 0 | 40 из 40 |
| Ubuntu 24.04, GCC 13.3 | `release`, `asan` | 0 | 122 из 122 |
| Windows, MSVC | `windows-debug`, `windows-release` | 0 | 55 из 55 |
| Windows, Clang | `windows-clang` | 0 | 55 из 55 |

Модули с пакетами из этих сборок: Ubuntu 26.04 и 24.04, `release` и `asan` — 5 из 5; Windows, `windows-debug` и `windows-release` — 2 из 2. Формат чистый в обоих репозиториях.

Живой сценарий на Ubuntu 26.04. Поставка собрана сценариями CI из пакетов обеих Ubuntu и Windows, модуль `trade` добавлен из своего архива:

```
Поставка: 0.0.1-20eab7c0
Клиенты: linux-x86_64 0.0.1-33bd0fe4, windows-x86_64 0.0.1-6678c49c
demo611: готова
```

- `status`, журнал и `server-info` показывают те же версии;
- клиент из `clients/linux-x86_64` входит в базу и видит картотеки;
- клиенту из пакета разработчика отказано: «Этот клиент не из поставки сервера: другой файл bin/platform_client»;
- лишний байт в файле клиента для Windows — сервер не запускается и называет файл, код 1.

Сценарии публикации обоих репозиториев пройдены с заглушкой вместо `gh`: состав архивов и команды верные, в GitHub ничего не отправлялось.

## 3. Отклонения от задания

Нет.

## 4. Проблемы и вопросы

- Первый прогон `windows-release` упал на двух тестах `AsyncConnection`. Причина — устаревший объектный файл в каталоге сборки: ninja не записал его зависимости. После его пересборки тесты зелёные, код не менялся.
- CI не запускался. Клиент из `clients/windows-x86_64` с настоящим сервером не проверялся.
- Выпустить модуль меткой можно только после первой выпущенной версии платформы.
- Предварительные архивы модулей подходят только к тому пакету `dev`, с которым собраны: обновилась платформа — CI модулей запускают кнопкой.
