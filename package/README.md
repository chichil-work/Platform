# Пакет платформы

Всё, что нужно, чтобы написать модуль и проверить его на настоящем сервере. Исходники платформы не нужны.

| Каталог или файл | Что там |
|---|---|
| `bin/` | Клиент `platform_client`, на Linux ещё и сервер `platform_server` |
| `include/platform/kernel/` | API общей части модуля: Record, поля, проверка значений |
| `include/platform/storage/` | API серверной части: версия модуля, обновления, демо-данные. Только на Linux |
| `lib/` | Библиотеки платформы и функции CMake |
| `lib/modules/` | Сюда ставятся модули, каждый в свой каталог. В самом пакете модулей нет |
| `example/` | Готовый маленький модуль, с него удобно начать |
| `platform.txt` | Версия платформы и чем она собрана |

## Что установить

Компилятор нужен тот же, что у пакета: он записан в `platform.txt`, в строке `key`. CMake — 3.22 или новее.

- Ubuntu 24.04 и 26.04 — для каждой свой пакет:

  ```bash
  sudo apt install g++ cmake make postgresql libpqxx-dev libprotobuf-dev libssl-dev
  ```

- Windows 10 (1903 и новее) и 11: Visual Studio 2026 или её Build Tools с C++, CMake и Ninja. Команды — в окне `x64 Native Tools Command Prompt for VS`. Сервера под Windows нет, собирается только общая часть модуля.

## Собрать модуль

Скопируйте `example` в свой каталог и собирайте там. `ПАКЕТ` — полный путь к распакованному пакету:

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=ПАКЕТ -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build
```

В Windows к первой команде добавьте `-G Ninja`. `CMAKE_BUILD_TYPE` там должен совпадать с пакетом: `Release` для `windows-release`, `Debug` для `windows-debug`.

`cmake --install` кладёт модуль в `lib/modules` этого же пакета. Проверьте, что платформа его берёт:

```bash
ПАКЕТ/bin/platform_server check-modules
```

Ожидается `example 1.0.0: годен`. Если нет, причина — в выводе.

## Попробовать модуль на базе

Серверу нужна учётная запись PostgreSQL с правом создавать базы, один раз:

```bash
sudo -u postgres createuser --createdb "$USER"
```

Модули базы перечисляет файл `infobases/ИМЯ.conf` рядом с файлом настроек сервера:

```bash
mkdir -p ~/platform-dev/infobases
touch ~/platform-dev/server.conf
echo 'modules = example' > ~/platform-dev/infobases/demo.conf
ПАКЕТ/bin/platform_server --config ~/platform-dev/server.conf create-infobase demo
```

Изменили описания Record — соберите и установите модуль снова, потом обновите базу командой `update-infobase demo`. Все команды — `platform_server help`.

## Проверка на ошибки памяти

Пакет с `asan` в имени собран с AddressSanitizer и UndefinedBehaviorSanitizer. Модуль с ним собирается так же, нужные флаги включатся сами. Для работы такой пакет слишком медленный.

## Когда пересобирать

Модуль работает с той платформой, с которой собран. Вышла новая версия — соберите его с новым пакетом. Исправления одной версии, например `1.4.1` после `1.4.0`, открытых заголовков не меняют: модуль для них подходит прежний.
