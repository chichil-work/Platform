#include "Console.hpp"
#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "SampleModules.hpp"
#include "TestDelivery.hpp"
#include "TestFolder.hpp"
#include "TestProxy.hpp"
#include <platform/client/ClientModules.hpp>
#include <platform/client/RestartCode.hpp>
#include <platform/kernel/PlatformModule.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <functional>
#include <istream>
#include <memory>
#include <sstream>
#include <streambuf>
#include <string>
#include <utility>
#include <vector>

using platform::client::Console;
using platform::client::ConsoleOptions;
using platform::client::kRestartCode;
using platform::client::loadClientModules;
using platform::client::runConsole;
using platform::client::schemaFrom;
using platform::client::test::TestFolder;
using platform::kernel::kRegularUserId;
using platform::server::configurationOf;
using platform::server::Delivery;
using platform::server::InfobaseManager;
using platform::server::OpenedInfobases;
using platform::server::test::InfobaseTest;
using platform::server::test::RunningServer;
using platform::server::test::sampleModules;
using platform::server::test::TestDelivery;
using platform::server::test::TestProxy;

namespace {

// Консоль, у которой каждая команда возвращает то, что напечатала.
class Dialog {
public:
    Dialog(const ConsoleOptions& options, const std::string& password)
        : console_(options, password, output_), greeting_(output_.str()) {}

    // Что напечатано сразу после входа.
    const std::string& greeting() const { return greeting_; }

    std::string run(const std::string& line) {
        output_.str({});
        EXPECT_TRUE(console_.execute(line)) << line;
        return output_.str();
    }

private:
    std::ostringstream output_;
    Console console_;
    std::string greeting_;
};

// Человек за клавиатурой: набирает команды, потом что-то происходит, а он всё смотрит на запись.
class Keyboard : public std::streambuf {
public:
    Keyboard(std::string commands, std::function<void()> then)
        : line_(std::move(commands)), then_(std::move(then)) {
        setg(line_.data(), line_.data(), line_.data() + line_.size());
    }

protected:
    int_type underflow() override {
        if (then_) {
            std::exchange(then_, nullptr)();
        }
        line_ = "show\n";
        setg(line_.data(), line_.data(), line_.data() + line_.size());
        return traits_type::to_int_type(line_.front());
    }

private:
    std::string line_;
    std::function<void()> then_;
};

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

// Дожидается, пока opened покажет список открытым или закрытым: об этом сообщает отдельное
// уведомление, оно может ещё идти.
bool waitList(Dialog& dialog, const std::string& record, bool opened) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (std::chrono::steady_clock::now() < deadline) {
        if (contains(dialog.run("opened"), "Список " + record + ": list " + record) == opened) {
            return true;
        }
    }
    return false;
}

// id новой записи. До и после ответа на new могут стоять уведомления с других терминалов.
std::string createIn(Dialog& dialog, const std::string& record) {
    const std::string answer = dialog.run("new " + record);
    const std::string prefix = "Новая запись " + record + ' ';
    const std::size_t start = answer.find(prefix);
    if (start == std::string::npos) {
        ADD_FAILURE() << answer;
        return {};
    }
    std::string id;
    std::istringstream(answer.substr(start + prefix.size())) >> id;
    return id;
}

} // namespace

// Каталог картотек, список, конфликт, несколько открытых записей, в том числе на двух терминалах,
// обрыв связи, уведомление и отказ в правах - через команды консольного клиента.
TEST_F(InfobaseTest, ConsoleClientsEditSameRecord) {
    InfobaseManager databases = manager(configurationOf(sampleModules().modules));
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    databases.setPassword(name_, "user", "пароль");
    OpenedInfobases opened = databases.openAll(1);
    const RunningServer server(manager(configurationOf(sampleModules().modules)),
                               std::move(opened));
    const ConsoleOptions admin{.address = server.address(),
                               .infobase = name_,
                               .login = "admin",
                               .schemaOf = schemaFrom(loadClientModules(PLATFORM_TEST_MODULES))};
    const auto optionsFor = [&admin](const platform::client::ServerAddress& address,
                                     const std::string& login) {
        ConsoleOptions options = admin;
        options.address = address;
        options.login = login;
        return options;
    };

    Dialog first(admin, "секрет");
    // Открывать нечего, поэтому сразу виден каталог (D-133).
    EXPECT_TRUE(contains(first.greeting(), "Образец\n"
                                           "  1. sample_note\n"
                                           "  2. Единицы       sample_unit\n"
                                           "  3. Товары        sample_product\n"
                                           "Администрирование\n"
                                           "  4. Пользователи  platform_user\n"))
        << first.greeting();
    EXPECT_TRUE(contains(first.run("more"), "Это были все картотеки"));
    EXPECT_FALSE(contains(first.run("help"), "sample_product"));
    EXPECT_TRUE(contains(first.run("list Товары"), "Нет картотеки Товары"));
    EXPECT_TRUE(contains(first.run("list ~нет такой"), "\"нет такой\" нет"));
    const std::string unit = createIn(first, "sample_unit");
    first.run("set title шт");
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 1"));
    const std::string product = createIn(first, "sample_product");
    // Обязательные поля не заполнены.
    EXPECT_TRUE(contains(first.run("save"), "Наименование (title): "));
    // Без кавычек второе слово не теряется молча.
    EXPECT_TRUE(contains(first.run("set title Болт М8"), "Формат команды"));
    first.run("set title \"Болт М8\"");
    first.run("set unit " + unit);
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 1"));
    EXPECT_TRUE(contains(first.run("save"), "Изменений нет, версия 1"));

    TestProxy proxy(server.port());
    Dialog second(optionsFor(proxy.address(server.address()), "admin"), "секрет");
    const std::string openProduct = "open sample_product " + product;
    // Запись находят в списке, ссылка видна представлением (D-102).
    EXPECT_TRUE(contains(first.run("open 1"), "Сначала откройте картотеку"));
    EXPECT_TRUE(contains(first.run("list 3"), "  1. title=Болт М8  unit=шт  created_at="));
    EXPECT_TRUE(contains(first.run("open 1"), "sample_product " + product + ", версия 1"));
    EXPECT_TRUE(contains(first.run("list sample_product title~гайка"), "Записей нет"));
    const std::string users = first.run("list platform_user sort:login rows:2");
    EXPECT_TRUE(contains(users, "  2. ")) << users;
    EXPECT_TRUE(contains(users, "дальше - more")) << users;
    // Отказ сервера не отменяет показанный список: more ниже продолжает его.
    EXPECT_TRUE(contains(first.run("list sample_product sort:unit"), "сортировать нельзя"));
    EXPECT_TRUE(contains(first.run("open sample_product"), "Формат команды: open"));
    // Список закрыли на другом терминале: more показывает остаток, но снова его не открывает.
    EXPECT_TRUE(waitList(second, "platform_user", true));
    EXPECT_TRUE(contains(second.run("close platform_user"), "Список закрыт"));
    EXPECT_TRUE(waitList(first, "platform_user", false));
    const std::string rest = first.run("more");
    EXPECT_TRUE(contains(rest, "  3. name=")) << rest;
    EXPECT_TRUE(contains(first.run("more"), "Это были все записи"));
    EXPECT_FALSE(contains(first.run("opened"), "Список platform_user"));
    EXPECT_TRUE(contains(first.run("traffic"), "С прошлой команды"));
    // После закрытия здесь следующей части нет.
    first.run("list platform_user rows:1");
    first.run("list sample_unit");
    first.run("list platform_role rows:1");
    EXPECT_TRUE(contains(first.run("close lists except:sample_produkt"), "sample_produkt"));
    EXPECT_TRUE(contains(first.run("close lists sample_unit"), "Формат команды"));
    const std::string closed = first.run("close lists except:sample_product,sample_note");
    for (const char* record : {"platform_user", "sample_unit", "platform_role"}) {
        EXPECT_TRUE(contains(closed, record)) << closed;
        EXPECT_TRUE(waitList(second, record, false)) << record;
    }
    EXPECT_TRUE(contains(closed, "Остались открытыми списки: sample_product\n")) << closed;
    EXPECT_TRUE(contains(first.run("more"), "Сначала откройте картотеку"));
    EXPECT_TRUE(contains(first.run("close lists except:sample_product"), "Закрывать нечего"));
    // Открытое на одном терминале есть и на другом (D-090).
    const std::string shared = second.run("opened");
    EXPECT_TRUE(contains(shared, "1. sample_unit " + unit + ", здесь не загружена")) << shared;
    EXPECT_TRUE(waitList(second, "sample_product", true));
    EXPECT_TRUE(contains(second.run("close 2"), "Формат команды"));
    EXPECT_TRUE(contains(second.run("close sample_product"), "Список закрыт"));
    EXPECT_FALSE(contains(second.run("opened"), "Список sample_product"));
    EXPECT_TRUE(contains(second.run("use 2"), "sample_product " + product + ", версия 1"));
    EXPECT_TRUE(contains(second.run("close sample_product"), "закрывает close без имени"));
    // Раньше, чем сохранит первый: запись без своих правок обновилась бы сама.
    second.run("set title \"Болт М12\"");
    first.run("set title \"Болт М10\"");
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 2"));
    EXPECT_TRUE(contains(second.run("save"), "запись уже изменили, у вас версия 1"));
    // Наименование изменили обе стороны: без выбора сохранить нельзя.
    EXPECT_TRUE(contains(second.run("carry"), "Наименование: у вас Болт М12, на сервере Болт М10"));
    EXPECT_TRUE(contains(second.run("save"), "Сначала выберите"));
    EXPECT_TRUE(contains(second.run("mine 1"), "Готово"));
    // Связь порвалась с несохранённой правкой: команда дожидается подключения.
    proxy.cut();
    EXPECT_TRUE(contains(second.run("save"), "Сохранено, версия 3"));

    // Открыты две записи. Несохранённое не пропадает без подтверждения.
    const std::string both = first.run("opened");
    EXPECT_TRUE(contains(both, unit)) << both;
    EXPECT_TRUE(contains(both, "* 2. sample_product " + product)) << both;
    first.run("set title Лишнее");
    EXPECT_TRUE(contains(first.run("reload"), "reload yes"));
    EXPECT_TRUE(contains(first.run("reload yes"), "Наименование (title) = Болт М12"));
    EXPECT_TRUE(contains(first.run("use 1"), "Наименование (title) = шт"));
    EXPECT_TRUE(contains(first.run("close"), "Текущая запись: sample_product " + product));

    // История и возврат версии обычным сохранением (D-136).
    const std::string history = first.run("history");
    EXPECT_TRUE(contains(history, "  Версия 3, ")) << history;
    EXPECT_TRUE(contains(history, "    Наименование: было Болт М8, стало Болт М10\n")) << history;
    EXPECT_TRUE(contains(history, ", Администратор, создана\n")) << history;
    EXPECT_TRUE(contains(first.run("more"), "Это была вся история"));
    first.run("set title Лишнее");
    EXPECT_TRUE(contains(first.run("revert 1"), "revert 1 yes"));
    EXPECT_TRUE(contains(first.run("revert 4 yes"), "от 1 до 3"));
    const std::string reverted = first.run("revert 1 yes");
    EXPECT_TRUE(contains(reverted, "  Наименование (title) = Болт М8\n  Единица (unit) = шт\n"))
        << reverted;
    EXPECT_TRUE(contains(reverted, "Запись как в версии 1")) << reverted;
    first.run("reload yes");

    // Все записи сразу: остаются исключённые и с несохранёнными правками.
    first.run("open sample_unit " + unit);
    first.run("set title штука");
    EXPECT_TRUE(contains(first.run("close records sample_unit"), "Формат команды"));
    const std::string untouched = first.run("close records except:sample_product");
    EXPECT_TRUE(contains(untouched, "Закрывать нечего\nОстались открытыми записи:\n")) << untouched;
    const std::string some = first.run("close records");
    EXPECT_TRUE(contains(some, "Закрыто записей: 1\nОстались открытыми записи:\n  sample_unit " +
                                   unit + ", версия 1, есть несохранённые изменения"))
        << some;
    first.run("reload yes");
    EXPECT_TRUE(contains(first.run("close records"), "Закрыто записей: 1"));
    EXPECT_TRUE(contains(first.run("close records"), "Открытых записей нет"));
    first.run(openProduct);
    EXPECT_TRUE(contains(first.run("close lists"), "Записи закрывает close records"));
    first.run("list sample_unit");
    first.run("list sample_product");
    const std::string all = first.run("close all except:sample_unit");
    EXPECT_TRUE(contains(all, "Закрыты списки: sample_product\nЗакрыто записей: 1\n"
                              "Остались открытыми списки: sample_unit\n"))
        << all;
    EXPECT_TRUE(contains(first.run("close all"), "Закрыты списки: sample_unit\n"));
    EXPECT_TRUE(contains(first.run("close all"), "Открытых записей и списков нет"));
    first.run(openProduct);

    // Первый watch подписывает, следующий печатает и то, что пришло между ними.
    second.run("watch 1 sample_product");
    first.run("set title \"Болт М16\"");
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 4"));
    // Обязательные поля не заполнены: отложить можно, сохранить - нет.
    const std::string unfinishedProduct = createIn(first, "sample_product");
    first.run("set unit " + unit);
    EXPECT_TRUE(contains(first.run("postpone"), "Отложено"));
    const std::string heard = second.run("watch 3 sample_product");
    EXPECT_TRUE(contains(heard, "Изменена sample_product " + product + ": версия 4")) << heard;
    // Единицу закрыл первый.
    EXPECT_FALSE(contains(second.run("opened"), unit));
    // Отложенное на одном терминале сохраняют на другом (D-091).
    EXPECT_TRUE(contains(second.run("resume 1"), "Сначала postponed"));
    EXPECT_TRUE(contains(second.run("postponed"), "1. sample_product " + unfinishedProduct));
    EXPECT_TRUE(contains(second.run("drop 1"), "drop 1 yes"));
    EXPECT_TRUE(contains(second.run("resume 1"), "новая, ещё не сохранена"));
    second.run("set title Шуруп");
    EXPECT_TRUE(contains(second.run("save"), "Сохранено, версия 1"));
    EXPECT_TRUE(contains(second.run("postponed"), "Отложенного нет"));

    Dialog user(optionsFor(server.address(), "user"), "пароль");
    EXPECT_TRUE(contains(user.greeting(), "Доступных вам картотек нет"));
    EXPECT_TRUE(contains(user.run(openProduct), "записи нет"));

    const std::string role = createIn(first, "platform_role");
    first.run("set name Кладовщик");
    first.run("add rights record=sample_product read=true");
    first.run("add rights record=sample_unit read=true");
    // Ошибка во втором поле не оставляет половину строки.
    first.run("add rights record=sample_unit read=yes");
    first.run("remove rights 2");
    const std::string rights = first.run("show");
    EXPECT_TRUE(contains(rights, "  Права (rights): Картотека (record), Чтение (read)")) << rights;
    EXPECT_TRUE(contains(rights, "    1.  Картотека=sample_product  Чтение=true")) << rights;
    EXPECT_FALSE(contains(rights, "Картотека=sample_unit")) << rights;
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 1"));
    first.run("open platform_user " + kRegularUserId.toString());
    first.run("add roles role=" + role);
    EXPECT_TRUE(contains(first.run("save"), "Сохранено"));
    EXPECT_TRUE(contains(first.run("history"), "    Роли: добавлена строка 1\n"));

    // Роль действует без повторного входа, чужого в каталоге нет.
    const std::string granted = user.run("list");
    EXPECT_TRUE(contains(granted, "  1. Товары  sample_product\nОткрыть")) << granted;
    // Единицы читать нельзя, а представление по ссылке видно (D-138).
    EXPECT_TRUE(contains(user.run(openProduct), "(title) = Болт М16\n  Единица (unit) = шт\n"));
    user.run("set title Винт");
    EXPECT_TRUE(contains(user.run("save"), "Нет права"));
    user.run("mark");
    EXPECT_TRUE(contains(user.run("show"), "помечена на удаление"));

    // Строки табличной части в сравнении и в истории.
    const std::string openRole = "open platform_role " + role;
    first.run(openRole);
    second.run(openRole);
    second.run("add rights record=sample_unit read=true");
    second.run("remove rights 1");
    first.run("set name Продавец");
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 2"));
    EXPECT_TRUE(contains(second.run("save"), "запись уже изменили"));
    const std::string compared = second.run("compare");
    EXPECT_TRUE(contains(compared, "Права: ваша строка Картотека=sample_unit Чтение=true"))
        << compared;
    EXPECT_TRUE(contains(compared, "Права: вы удалили строку Картотека=sample_product Чтение=true"))
        << compared;
    second.run("mine 1");
    second.run("mine 2");
    EXPECT_TRUE(contains(second.run("save"), "Сохранено, версия 3"));
    const std::string rows = second.run("history");
    EXPECT_TRUE(contains(rows, "    Права: удалена строка  Картотека=sample_product  Чтение=true"))
        << rows;

    // runConsole читает команды из потока до quit.
    std::istringstream input("show\nquit\nshow\n");
    std::ostringstream output;
    std::ostringstream errors;
    EXPECT_EQ(runConsole(admin, "секрет", input, output, errors), 0) << errors.str();
    EXPECT_TRUE(contains(output.str(), "Нет открытой записи"));
    EXPECT_EQ(runConsole(admin, "неверный", input, output, errors), 1);
    EXPECT_FALSE(errors.str().empty());

    // Несохранённое ждёт следующего запуска (D-092).
    const TestFolder folder;
    ConsoleOptions withDrafts = admin;
    withDrafts.drafts = folder.path();
    std::istringstream unfinished("list ~ЕДИНИЦЫ\nnew 1\nset title кг\nquit\n");
    EXPECT_EQ(runConsole(withDrafts, "секрет", unfinished, output, errors), 0);
    output.str({});
    std::istringstream finished("save\nquit\n");
    EXPECT_EQ(runConsole(withDrafts, "секрет", finished, output, errors), 0);
    EXPECT_TRUE(contains(output.str(), "Осталось с прошлого запуска: sample_unit"));
    EXPECT_TRUE(contains(output.str(), "Сохранено, версия 1")) << output.str();

    // Сервер обновили при открытом клиенте (D-141).
    const TestDelivery delivery;
    const RunningServer updated(manager(configurationOf(sampleModules().modules)), {}, {}, nullptr,
                                server.certificate(),
                                std::make_shared<const Delivery>(delivery.read()));
    TestProxy gate(server.port());
    withDrafts.address = gate.address(server.address());
    for (const bool human : {true, false}) {
        gate.connectTo(server.port());
        withDrafts.prompt = human;
        Keyboard keyboard("new sample_unit\nset title литр\n", [&gate, &updated] {
            gate.connectTo(updated.port());
            gate.cut();
        });
        std::istream typed(&keyboard);
        errors.str({});
        EXPECT_EQ(runConsole(withDrafts, "секрет", typed, output, errors),
                  human ? kRestartCode : 1);
        EXPECT_TRUE(contains(errors.str(), "поставит и запустит загрузчик")) << errors.str();
    }
    gate.connectTo(server.port());
    output.str({});
    std::istringstream after("opened\nquit\n");
    EXPECT_EQ(runConsole(withDrafts, "секрет", after, output, errors), 0);
    EXPECT_TRUE(contains(output.str(), "Осталось с прошлого запуска: sample_unit"));
}
