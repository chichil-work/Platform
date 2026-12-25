#include "Console.hpp"
#include "ConsoleInput.hpp"
#include "InfobaseTest.hpp"
#include "InstalledModules.hpp"
#include "RunningServer.hpp"
#include "TestFolder.hpp"
#include "TestProxy.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/RecordList.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using platform::client::Console;
using platform::client::ConsoleOptions;
using platform::client::parseList;
using platform::client::runConsole;
using platform::client::UsageError;
using platform::client::words;
using platform::kernel::Comparison;
using platform::kernel::kRegularUserId;
using platform::kernel::ListQuery;
using platform::kernel::Value;
using platform::server::InfobaseManager;
using platform::server::installedModules;
using platform::server::OpenedInfobases;
using platform::server::test::InfobaseTest;
using platform::server::test::RunningServer;
using platform::server::test::TestFolder;
using platform::server::test::TestProxy;

namespace {

// Консоль, у которой каждая команда возвращает то, что напечатала.
class Dialog {
public:
    Dialog(const ConsoleOptions& options, const std::string& password)
        : console_(options, password, output_) {}

    std::string run(const std::string& line) {
        output_.str({});
        EXPECT_TRUE(console_.execute(line)) << line;
        return output_.str();
    }

private:
    std::ostringstream output_;
    Console console_;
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

// Как набранное в команде list становится запросом.
TEST(ConsoleInput, ParsesList) {
    const platform::kernel::Schema schema = installedModules().schema;
    const auto parse = [&schema](const std::string& line) {
        return parseList(words(line), schema);
    };
    const ListQuery usual = parse("list trade_product");
    EXPECT_EQ(usual.fields, (std::vector<std::string>{"title", "unit"}));
    EXPECT_EQ(usual.sort.field, "created_at");
    EXPECT_TRUE(usual.sort.descending);
    EXPECT_FALSE(usual.withDeleted);
    EXPECT_TRUE(usual.conditions.empty());

    const ListQuery query = parse("list trade_receipt date>2026-12-01 date<2026-12-31 "
                                  "comment~\"два слова\" comment!=а=б warehouse= warehouse!= "
                                  "sort:-date fields:date,comment rows:5 deleted");
    const std::vector<std::pair<std::string, Comparison>> expected = {
        {"date", Comparison::Greater},     {"date", Comparison::Less},
        {"comment", Comparison::Contains}, {"comment", Comparison::NotEqual},
        {"warehouse", Comparison::Empty},  {"warehouse", Comparison::NotEmpty},
    };
    ASSERT_EQ(query.conditions.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(query.conditions[i].field, expected[i].first);
        EXPECT_EQ(query.conditions[i].comparison, expected[i].second) << i;
    }
    EXPECT_EQ(query.conditions[2].value, Value(std::string("два слова")));
    EXPECT_EQ(query.conditions[3].value, Value(std::string("а=б")));
    EXPECT_EQ(query.sort.field, "date");
    EXPECT_TRUE(query.sort.descending);
    EXPECT_FALSE(parse("list trade_receipt sort:date").sort.descending);
    EXPECT_EQ(query.fields, (std::vector<std::string>{"date", "comment"}));
    EXPECT_EQ(query.limit, 5U);
    EXPECT_TRUE(query.withDeleted);

    for (const char* wrong : {"list", "list trade_receipt date", "list trade_receipt =1",
                              "list trade_receipt date!1", "list trade_receipt date>",
                              "list trade_receipt weight=1", "list trade_receipt rows:501"}) {
        EXPECT_THROW(parse(wrong), UsageError) << wrong;
    }
}

// Список, конфликт, несколько открытых записей, в том числе на двух терминалах, обрыв связи,
// уведомление и отказ в правах - через команды консольного клиента.
TEST_F(InfobaseTest, ConsoleClientsEditSameRecord) {
    InfobaseManager databases = manager(installedModules());
    databases.create(name_);
    databases.setPassword(name_, "admin", "секрет");
    databases.setPassword(name_, "user", "пароль");
    OpenedInfobases opened = databases.openAll(1);
    const RunningServer server(manager(installedModules()), std::move(opened));
    const ConsoleOptions admin{server.address(), name_, "admin"};

    Dialog first(admin, "секрет");
    const std::string unit = createIn(first, "trade_unit");
    first.run("set title шт");
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 1"));
    const std::string product = createIn(first, "trade_product");
    // Обязательные поля не заполнены.
    EXPECT_TRUE(contains(first.run("save"), "title: "));
    // Без кавычек второе слово не теряется молча.
    EXPECT_TRUE(contains(first.run("set title Болт М8"), "Формат команды"));
    first.run("set title \"Болт М8\"");
    first.run("set unit " + unit);
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 1"));
    EXPECT_TRUE(contains(first.run("save"), "Изменений нет, версия 1"));

    TestProxy proxy(server.port());
    Dialog second({proxy.address(server.address()), name_, "admin"}, "секрет");
    const std::string openProduct = "open trade_product " + product;
    // Запись находят в списке, ссылка видна представлением (D-102).
    EXPECT_TRUE(contains(first.run("open 1"), "Сначала list RECORD"));
    EXPECT_TRUE(
        contains(first.run("list trade_product"), "  1. title=Болт М8  unit=шт  created_at="));
    EXPECT_TRUE(contains(first.run("open 1"), "trade_product " + product + ", версия 1"));
    EXPECT_TRUE(contains(first.run("list trade_product sort:unit"), "сортировать нельзя"));
    EXPECT_TRUE(contains(first.run("list trade_product title~гайка"), "Записей нет"));
    const std::string users = first.run("list platform_user sort:login rows:2");
    EXPECT_TRUE(contains(users, "  2. ")) << users;
    EXPECT_TRUE(contains(users, "дальше - more")) << users;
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
    first.run("list trade_unit");
    first.run("list platform_role rows:1");
    EXPECT_TRUE(contains(first.run("close lists except:trade_produkt"), "trade_produkt"));
    EXPECT_TRUE(contains(first.run("close lists trade_unit"), "Формат команды"));
    const std::string closed = first.run("close lists except:trade_product,trade_receipt");
    for (const char* record : {"platform_user", "trade_unit", "platform_role"}) {
        EXPECT_TRUE(contains(closed, record)) << closed;
        EXPECT_TRUE(waitList(second, record, false)) << record;
    }
    EXPECT_TRUE(contains(closed, "Остались открытыми: trade_product\n")) << closed;
    EXPECT_TRUE(contains(first.run("more"), "Сначала list RECORD"));
    EXPECT_TRUE(contains(first.run("close lists except:trade_product"), "Закрывать нечего"));
    // Открытое на одном терминале есть и на другом (D-090).
    const std::string shared = second.run("opened");
    EXPECT_TRUE(contains(shared, "1. trade_unit " + unit + ", здесь не загружена")) << shared;
    EXPECT_TRUE(waitList(second, "trade_product", true));
    EXPECT_TRUE(contains(second.run("close 2"), "Формат команды"));
    EXPECT_TRUE(contains(second.run("close trade_product"), "Список закрыт"));
    EXPECT_FALSE(contains(second.run("opened"), "Список trade_product"));
    EXPECT_TRUE(contains(second.run("use 2"), "trade_product " + product + ", версия 1"));
    EXPECT_TRUE(contains(second.run("close trade_product"), "закрывает close без имени"));
    // Раньше, чем сохранит первый: запись без своих правок обновилась бы сама.
    second.run("set title \"Болт М12\"");
    first.run("set title \"Болт М10\"");
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 2"));
    EXPECT_TRUE(contains(second.run("save"), "запись уже изменили, у вас версия 1"));
    // Наименование изменили обе стороны: без выбора сохранить нельзя.
    EXPECT_TRUE(contains(second.run("carry"), "title: у вас Болт М12, на сервере Болт М10"));
    EXPECT_TRUE(contains(second.run("save"), "Сначала выберите"));
    EXPECT_TRUE(contains(second.run("mine 1"), "Готово"));
    // Связь порвалась с несохранённой правкой: команда дожидается подключения.
    proxy.cut();
    EXPECT_TRUE(contains(second.run("save"), "Сохранено, версия 3"));

    // Открыты две записи. Несохранённое не пропадает без подтверждения.
    const std::string both = first.run("opened");
    EXPECT_TRUE(contains(both, unit)) << both;
    EXPECT_TRUE(contains(both, "* 2. trade_product " + product)) << both;
    first.run("set title Лишнее");
    EXPECT_TRUE(contains(first.run("reload"), "reload yes"));
    EXPECT_TRUE(contains(first.run("reload yes"), "title = Болт М12"));
    EXPECT_TRUE(contains(first.run("use 1"), "title = шт"));
    EXPECT_TRUE(contains(first.run("close"), "Текущая запись: trade_product " + product));

    // Первый watch подписывает, следующий печатает и то, что пришло между ними.
    second.run("watch 1 trade_product");
    first.run("set title \"Болт М16\"");
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 4"));
    // Обязательные поля не заполнены: отложить можно, сохранить - нет.
    const std::string unfinishedProduct = createIn(first, "trade_product");
    first.run("set unit " + unit);
    EXPECT_TRUE(contains(first.run("postpone"), "Отложено"));
    const std::string heard = second.run("watch 3 trade_product");
    EXPECT_TRUE(contains(heard, "Изменена trade_product " + product + ": версия 4")) << heard;
    // Единицу закрыл первый.
    EXPECT_FALSE(contains(second.run("opened"), unit));
    // Отложенное на одном терминале сохраняют на другом (D-091).
    EXPECT_TRUE(contains(second.run("resume 1"), "Сначала postponed"));
    EXPECT_TRUE(contains(second.run("postponed"), "1. trade_product " + unfinishedProduct));
    EXPECT_TRUE(contains(second.run("drop 1"), "drop 1 yes"));
    EXPECT_TRUE(contains(second.run("resume 1"), "новая, ещё не сохранена"));
    second.run("set title Шуруп");
    EXPECT_TRUE(contains(second.run("save"), "Сохранено, версия 1"));
    EXPECT_TRUE(contains(second.run("postponed"), "Отложенного нет"));

    Dialog user({server.address(), name_, "user"}, "пароль");
    EXPECT_TRUE(contains(user.run(openProduct), "записи нет"));

    const std::string role = createIn(first, "platform_role");
    first.run("set name Кладовщик");
    first.run("add rights record=trade_product read=true");
    first.run("add rights record=trade_unit read=true");
    // Ошибка во втором поле не оставляет половину строки.
    first.run("add rights record=trade_unit read=yes");
    first.run("remove rights 2");
    EXPECT_FALSE(contains(first.run("show"), "record=trade_unit"));
    EXPECT_TRUE(contains(first.run("save"), "Сохранено, версия 1"));
    first.run("open platform_user " + kRegularUserId.toString());
    first.run("add roles role=" + role);
    EXPECT_TRUE(contains(first.run("save"), "Сохранено"));

    EXPECT_TRUE(contains(user.run(openProduct), "title = Болт М16"));
    user.run("set title Винт");
    EXPECT_TRUE(contains(user.run("save"), "Нет права"));
    user.run("mark");
    EXPECT_TRUE(contains(user.run("show"), "помечена на удаление"));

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
    const ConsoleOptions withDrafts{server.address(), name_, "admin", false, folder.path()};
    std::istringstream unfinished("new trade_unit\nset title кг\nquit\n");
    EXPECT_EQ(runConsole(withDrafts, "секрет", unfinished, output, errors), 0);
    output.str({});
    std::istringstream finished("save\nquit\n");
    EXPECT_EQ(runConsole(withDrafts, "секрет", finished, output, errors), 0);
    EXPECT_TRUE(contains(output.str(), "Осталось с прошлого запуска: trade_unit"));
    EXPECT_TRUE(contains(output.str(), "Сохранено, версия 1")) << output.str();
}
