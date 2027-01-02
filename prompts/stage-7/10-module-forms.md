# 7.10. Формы модулей

Написан под предложенное решение D-164 (открытый API форм).

## Цель

Модуль дополняет карточку (название, подсказка, группа, свой элемент) или заменяет её целиком. Разработчик собирает такую форму с одним пакетом платформы, на Linux и в Windows.

## Контекст

- Проект — платформа на C++20, корень репозитория — `Platform`, прикладные модули — соседний репозиторий `platform-modules`.
- Клиентская часть модуля уже загружается (7.2): своя библиотека, `platform_add_client_module` в `cmake/PlatformModules.cmake`, точка входа `PLATFORM_CLIENT_MODULE`, в паспорте ключи `client_library`, `client_hash`, `client_key`. Загрузка — `ui/src/FormModules.cpp`, негодная часть показывается предупреждением, модуль работает со стандартными формами.
- Открытые заголовки — `ui/include/platform/ui`: `ModuleForms` с единственным методом `createElement`, `ModuleElement`. Это был опыт: элемент вставляется вверху главного окна (`MainWindow::addModuleElement`, вызывает `Desktop::fill`).
- `platform_ui` — разделяемая библиотека, в ней только то, что видит модуль. Кода сети и Protobuf в ней нет.
- Стандартная карточка — `ui/src/RecordView` с `RecordActions` и `createFieldEditor` (7.6), части — `TablePartView` (7.7), создаёт её `WorkArea`.
- В пакет (`cmake/PlatformPackage.cmake`) окна пока не входят: нет ни `platform_ui`, ни `platform_desktop`. `PlatformModules.cmake` с пакетом на `platform_add_client_module` останавливается с ошибкой «пока нет в пакете платформы».
- `cmake/BuildDelivery.cmake` кладёт клиентам только общую библиотеку модуля (`shared_library`), клиентскую не кладёт. `cmake/PackModules.cmake` упаковывает каталог модуля целиком.
- Пример модуля заказчика — `platform-modules/examples/acme`: поле `acme_discount` в товаре `trade`.

## Зависимости

7.9. Сначала прочитай `reports/stage-7/02-module-form.md` и отчёты 7.6–7.9.

## Решения, под которые написана задача

- **D-020** — доработки заказчика живут в его модуле, чужой код не копируется.
- **D-126** — разработчику хватает пакета, исходников платформы он не видит.
- **D-149** — модуль заменяет форму или добавляет поля, группы и элементы. Порядок — по зависимостям модулей. Форму заменили два модуля, не зависящие друг от друга, или форма бросила исключение — открывается стандартная с предупреждением.
- **D-153** — всё, что форме нужно от данных, платформа даёт через интерфейсы `platform_ui`.
- **D-164 (предложено)** — состав API из пункта 2. Исключение из обработчика модуля платформа ловит сама только там, где сама его вызвала. `createElement` из опыта 7.2 убирается: элемент добавляют в карточку, а не в главное окно.

## Что сделать

1. **Сначала опыт с исключениями.** Qt не обещает, что исключение из слота можно поймать снаружи. Сделай в тестовом модуле кнопку, слот которой бросает, и попробуй перехват в `QApplication::notify` на обеих Ubuntu (`release` и `asan`) и в трёх сборках Windows. Ловится везде — оставь перехват последней защитой: предупреждение с именем модуля, вкладка переоткрывается со стандартной формой. Не ловится хоть где-то — перехвата нет, в инструкции правило «обработчик ловит свои исключения сам». Итог — в отчёт.
2. Открытый API в `ui/include/platform/ui`:

   ```cpp
   // Стандартная карточка, которую модуль дополняет. Поля и части - по именам из описания Record.
   class CardLayout {
   public:
       void setTitle(std::string_view field, const QString& title);
       void setHint(std::string_view field, const QString& hint);
       // Новая группа после всех прежних. Поля переходят в неё из своих мест.
       void addGroup(const QString& title, const std::vector<std::string>& fields);
       // Поле сразу после другого.
       void placeAfter(std::string_view field, std::string_view previous);
       void hide(std::string_view field);
       // Свой элемент внизу карточки. Создаёт его платформа, когда открывает карточку.
       void addElement(std::function<CardElement*(CardContext&, QWidget* parent)> create);
   };

   // Что форма знает о записи и может с ней сделать. Живёт дольше формы.
   class CardContext : public QObject {
       Q_OBJECT
   public:
       // Ссылка до следующей правки или возврата в цикл событий.
       virtual const kernel::Record& record() const = 0;
       virtual bool canChange() const = 0;
       // KernelError - значение не подходит полю, запись прежняя.
       virtual void edit(const std::function<void(kernel::Record&)>& change) = 0;
       virtual void save() = 0;
       // Обычные редакторы платформы, уже связанные с записью: со своими ошибками и выбором по ссылке.
       virtual QWidget* createField(std::string_view field, QWidget* parent) = 0;
       virtual QWidget* createTablePart(std::string_view part, QWidget* parent) = 0;
   Q_SIGNALS:
       // Запись изменилась: здесь, на сервере или стала доступна для правки.
       void changed();
   };

   class CardElement : public QWidget { /* сигнал messagePosted, как у прежнего ModuleElement */ };

   class ModuleForms {
   public:
       // Вызывается для каждого Record, который модуль видит в схеме.
       virtual void extendCard(const kernel::RecordDescriptor& record, CardLayout& layout) const {}
       // nullptr - карточку этого Record модуль не заменяет.
       virtual CardElement* createCard(const kernel::RecordDescriptor& record, CardContext& context,
                                       QWidget* parent) const { return nullptr; }
   };
   ```

   Неизвестное поле в `CardLayout` — предупреждение с именем модуля, остальное применяется. Обязательное поле спрятать нельзя: тоже предупреждение. Кнопки, полоса конфликта, ошибки без своего поля и «Сохранить» всегда принадлежат платформе, заменённая форма занимает только место полей. Поле с ошибкой, которого в форме нет, называется в списке ошибок.
   Названия из `CardLayout` видны и в ошибках карточки, в выборе правок и истории.
3. `ui/src`: `RecordView` строится по `CardLayout`. Правила порядка и замены — отдельный класс `CardForms` без виджетов: модули по зависимостям, последний из цепочки зависимых выигрывает, два независимых — стандартная и предупреждение.
4. Пакет: `platform_ui` (библиотека, заголовки `include/platform/ui`, ключ сборки), `platform_desktop`, `find_package(Qt6 6.4)` — только если проект зовёт `platform_add_client_module`, чтобы модулю без форм Qt не понадобился. Нет Qt или другая его версия — ошибка при конфигурации с объяснением. Библиотеки Qt в пакет не класть, это 7.11.
   `package/example` получает клиентскую часть, `package/CheckPackage.cmake` её собирает.
5. `BuildDelivery.cmake`: клиентам кладётся и библиотека из `client_library`, если она в паспорте есть. Серверу она не нужна.
6. `platform-modules/examples/acme`: клиентская часть — скидка в своей группе «Условия заказчика» с подсказкой «Не больше 20 %». CI и `CMakePresets.json` этого репозитория: Qt при сборке с формами.
7. Инструкция разработчику: раздел «Своя форма» в `package/README.md` — что установить, минимальный пример, замена карточки, что можно и чего нельзя в обработчиках, сроки жизни. Версия Qt должна совпадать с пакетом до второго числа.

## Тесты

- `ui/tests/CardFormsTest.cpp`, без сервера: порядок, две независимые замены, зависимые, неизвестное и обязательное поле, исключение из `extendCard` и `createCard`.
- `ui/tests/RecordViewTest.cpp`: карточка тестового модуля `sample` с группой, заменённая карточка правит и сохраняет.
- `Package.BuildsModule` собирает и загружает клиентскую часть. Проверка поставки — что клиентская библиотека доехала.
- Тесты `createElement` заменяются этими.

## Ограничения

- C++20, код под Qt 6.4. Имена: типы PascalCase, функции camelCase, поля с `_` в конце, константы `k…`. 4 пробела, строка до 100 символов, LF, UTF-8. В `ui` собран `QT_NO_KEYWORDS`.
- В открытых заголовках нет ничего из `client/` и `protocol/`.
- Каждый класс через границу — с `PLATFORM_UI_EXPORT` и виртуальным деструктором в `.cpp`.

## Не трогать

`docs/`, `prompts/`, `.vscode/`, `CLAUDE.md`, `kernel/`, `protocol/`, `server/src`, `storage/`, `client/src/Workspace.cpp`. В `platform-modules` — только `examples/acme`, CI, пресеты и `README.md`.

## Критерии приёмки

1. Сборка без предупреждений, тесты зелёные: `release` и `asan` на Ubuntu 26.04 и 24.04, `tsan` на 26.04, `windows-debug`, `windows-release`, `windows-clang`.
2. `platform-modules` собран с пакетами этих сборок на обеих Ubuntu и в Windows, `check-modules` пишет «годен» для `trade` и `acme`.
3. Модуль без форм собирается на машине без Qt.
4. `clang-format-18 --dry-run --Werror` молчит в обоих репозиториях.
5. Человек: в базе с `acme` скидка в своей группе карточки товара, в базе без него карточка обычная.

## Отчёт

`reports/stage-7/10-module-forms.md`: итог опыта с исключениями по каждой системе, что сделано, файлы, команды и итог каждой проверки, отклонения от промпта и почему, что не проверялось, вопросы.
