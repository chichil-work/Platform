# Поставка платформы

Сервер, клиенты под Linux и Windows и место для модулей. Собрана для одной версии Ubuntu: она указана в имени архива.

| Каталог или файл | Что там |
|---|---|
| `bin/platform_server` | Сервер |
| `lib/modules/` | Модули сервера, каждый в своём каталоге |
| `clients/linux-x86_64/`, `clients/windows-x86_64/` | Клиенты, которых сервер раздаёт. В каждом свои `bin` и `lib/modules` |
| `platform.txt` | Версия платформы и чем она собрана |
| `SHA256SUMS` | Хеши файлов платформы. По ним сервер при запуске проверяет поставку |

Файлы платформы не меняйте: испорченную поставку сервер не запустит. Новую версию распаковывают в новый каталог.

## Установить

Серверу нужен PostgreSQL и две библиотеки:

```bash
sudo apt install postgresql libpqxx-dev libprotobuf-dev
```

Модуль добавляют из его архива с `-delivery` в имени, для той же Ubuntu. Он раскладывается и серверу, и клиентам. Команду выполняют в каталоге поставки:

```bash
tar xzf ~/Downloads/trade-2.0.0-ubuntu-24.04-delivery.tar.gz --strip-components=1
```

Проверьте, что всё на месте. Базы эта команда не трогает:

```bash
bin/platform_server check-delivery
bin/platform_server check-modules
```

Все команды сервера — `bin/platform_server help`.
