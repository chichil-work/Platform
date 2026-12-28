#include "ConfiguredModules.hpp"

#include "CommandLine.hpp"
#include "Console.hpp"
#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "SampleModules.hpp"
#include "Settings.hpp"
#include "TestFolder.hpp"
#include <platform/client/ClientModules.hpp>
#include <platform/kernel/Module.hpp>
#include <platform/storage/ServerModule.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using platform::client::ClientModules;
using platform::client::Console;
using platform::client::ConsoleOptions;
using platform::client::loadClientModules;
using platform::client::schemaFrom;
using platform::client::ServerError;
using platform::client::test::TestFolder;
using platform::protocol::ErrorCode;
using platform::server::ConfiguredModules;
using platform::server::InfobaseManager;
using platform::server::InstalledModules;
using platform::server::OpenedInfobases;
using platform::server::parseInfobaseModules;
using platform::server::runCommand;
using platform::server::SettingsError;
using platform::server::test::InfobaseTest;
using platform::server::test::RunningServer;
using platform::server::test::sampleModules;

namespace {

// Модуль заказчика поверх sample: своя карточка и поле в чужом товаре. Следующая его сборка
// добавляет ещё одно поле.
class ExtraModule final : public platform::kernel::Module {
public:
    explicit ExtraModule(bool next) : next_(next) {}

    platform::kernel::ModuleDescriptor descriptor() const override {
        return {"extra", {"platform", "sample"}};
    }
    std::vector<platform::kernel::RecordDescriptor> records() const override {
        return {{"extra_card", platform::kernel::FieldSet({{"title", FieldType::text()}})}};
    }
    void extend(platform::kernel::SchemaBuilder& builder) const override {
        std::vector<platform::kernel::FieldDescriptor> fields = {
            {"extra_discount", FieldType::decimal(5, 2)}};
        if (next_) {
            fields.push_back({"extra_note", FieldType::text()});
        }
        builder.extendRecord("extra", "sample_product", std::move(fields));
    }

private:
    using FieldType = platform::kernel::FieldType;

    bool next_;
};

class ExtraServerModule final : public platform::storage::ServerModule {
public:
    explicit ExtraServerModule(bool next) : shared_(next) {}

    const platform::kernel::Module& shared() const override { return shared_; }
    platform::storage::ModuleUpdates updates() const override { return {"extra", 1, {}}; }

private:
    ExtraModule shared_;
};

const ExtraServerModule kExtra{false};
const ExtraServerModule kNextExtra{true};

struct Result {
    int code = 0;
    std::string output;
    std::string errors;
};

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

// Сервер с модулем sample и, если задан, extra. Наборы баз - файлы в folder.
class ConfiguredInfobaseTest : public InfobaseTest {
protected:
    InfobaseManager managerWith(const ExtraServerModule* extra) {
        InstalledModules installed = sampleModules();
        if (extra != nullptr) {
            installed.modules.push_back(extra);
        }
        return manager(std::make_unique<ConfiguredModules>(folder_.path(), std::move(installed)));
    }

    Result run(const std::vector<std::string>& arguments, const ExtraServerModule* extra) {
        std::ostringstream output;
        std::ostringstream errors;
        InfobaseManager infobases = managerWith(extra);
        const int code = runCommand(arguments, infobases, output, errors, {.waitForStop = [] {}});
        return {code, output.str(), errors.str()};
    }

    void configure(const std::string& infobase, const std::string& modules) {
        std::ofstream(fileOf(infobase)) << "modules = " << modules << '\n';
    }
    std::string fileOf(const std::string& infobase) const {
        return (folder_.path() / (infobase + ".conf")).string();
    }

    // Колонки товара, которые добавил модуль extra.
    std::string extraColumns(const std::string& infobase) {
        return query(infobase, "SELECT string_agg(column_name, ' ' ORDER BY column_name) "
                               "FROM information_schema.columns "
                               "WHERE table_name = 'sample_product' AND column_name LIKE 'extra%'");
    }

private:
    const TestFolder folder_;
};

} // namespace

// У баз одного сервера разные модули (D-116): разные таблицы и разные поля у клиентов, а обновления
// модуля ждут только базы, где он включён.
TEST_F(ConfiguredInfobaseTest, InfobasesDifferInModules) {
    const std::string plain = name_ + "b";
    const Result asked = run({"create-infobase", name_}, &kExtra);
    EXPECT_EQ(asked.code, 1);
    EXPECT_TRUE(contains(asked.errors, "Нет файла настроек базы " + fileOf(name_))) << asked.errors;
    EXPECT_TRUE(contains(asked.errors, "\nmodules = sample, extra\n")) << asked.errors;
    EXPECT_FALSE(server()->databaseExists("infobase_" + name_));

    configure(name_, "extra, sample");
    configure(plain, "sample");
    for (const std::string& infobase : {name_, plain}) {
        const Result created = run({"create-infobase", infobase}, &kExtra);
        EXPECT_EQ(created.code, 0) << created.errors;
        managerWith(&kExtra).setPassword(infobase, "admin", "секрет");
        // Демо-данные - только включённых модулей.
        EXPECT_EQ(run({"add-demo-data", infobase}, &kExtra).code, 0);
    }
    EXPECT_EQ(extraColumns(name_), "extra_discount");
    EXPECT_EQ(extraColumns(plain), "NULL");
    EXPECT_EQ(query(plain, "SELECT count(*) FROM information_schema.tables "
                           "WHERE table_name LIKE 'extra%'"),
              "0");
    {
        InfobaseManager databases = managerWith(&kExtra);
        OpenedInfobases opened = databases.openAll(1);
        const RunningServer server(managerWith(&kExtra), std::move(opened));
        // Поля нового товара у клиента с модулем sample и, если withExtra, extra.
        const auto fieldsOf = [&server](const std::string& infobase, bool withExtra) {
            ClientModules modules = loadClientModules(PLATFORM_TEST_MODULES);
            if (withExtra) {
                modules.modules.push_back(&kExtra.shared());
            }
            const ConsoleOptions options{.address = server.address(),
                                         .infobase = infobase,
                                         .login = "admin",
                                         .schemaOf = schemaFrom(std::move(modules))};
            std::ostringstream output;
            Console console(options, "секрет", output);
            console.execute("new sample_product");
            console.execute("show");
            return output.str();
        };
        EXPECT_TRUE(contains(fieldsOf(name_, true), "extra_discount = "));
        for (const bool withExtra : {true, false}) {
            const std::string fields = fieldsOf(plain, withExtra);
            EXPECT_TRUE(contains(fields, "Наименование (title) = ")) << fields;
            EXPECT_FALSE(contains(fields, "extra_discount")) << fields;
        }
        try {
            fieldsOf(name_, false);
            ADD_FAILURE() << "отказа нет";
        } catch (const ServerError& error) {
            EXPECT_EQ(error.code(), ErrorCode::SchemaMismatch);
            EXPECT_TRUE(contains(error.what(), "модуля extra нет в каталоге")) << error.what();
        }
    }
    const Result updated = run({"run"}, &kNextExtra);
    EXPECT_TRUE(contains(updated.output, name_ + ": закрыта, нужно обновление\n"
                                                 "    добавлена колонка sample_product.extra_note"))
        << updated.output;
    EXPECT_TRUE(contains(updated.output, plain + ": готова\n")) << updated.output;
}

// Правка файла выключает модуль, его данные возвращаются вместе с ним. Набор, который не собрать,
// закрывает только свою базу (D-089, D-116).
TEST_F(ConfiguredInfobaseTest, ModuleTurnsOffAndOn) {
    configure(name_, "sample, extra");
    ASSERT_EQ(run({"create-infobase", name_}, &kExtra).code, 0);
    execute(name_, "INSERT INTO extra_card (id, version, deleted, created_by, created_at, "
                   "updated_by, updated_at, title) VALUES ('00000000-0000-7000-8000-000000000002', "
                   "1, false, '00000000-0000-8000-8000-000000000003', now(), "
                   "'00000000-0000-8000-8000-000000000003', now(), 'Карта')");
    const std::vector<std::string> update = {"update-infobase", name_};
    std::vector<std::string> confirm = update;
    confirm.emplace_back("--allow-data-loss");
    {
        SCOPED_TRACE("набор не собрать");
        const std::string plain = name_ + "b";
        configure(plain, "");
        ASSERT_EQ(run({"create-infobase", plain}, &kExtra).code, 0);
        const auto expectClosed = [&](const ExtraServerModule* extra, const std::string& reason) {
            const Result result = run({"run"}, extra);
            EXPECT_TRUE(contains(result.output, name_ +
                                                    ": закрыта, набор её модулей не собрать, "
                                                    "база не изменена\n    " +
                                                    reason))
                << result.output;
            EXPECT_TRUE(contains(result.output, plain + ": готова\n")) << result.output;
            EXPECT_EQ(run(confirm, extra).code, 1);
        };
        expectClosed(nullptr, "модуля extra нет на сервере");
        configure(name_, "extra");
        expectClosed(&kExtra, "модулю extra нужен модуль sample, а его нет в " + fileOf(name_));
        configure(name_, "sample, Extra");
        expectClosed(&kExtra, fileOf(name_) + ":1: ");
        // Файл пропал: модули остаются прежние, данные никуда не откладываются.
        std::filesystem::remove(fileOf(name_));
        const Result kept = run(update, &kExtra);
        EXPECT_EQ(kept.output, name_ + ": готова\n    файла " + fileOf(name_) +
                                   " нет, модули прежние: platform, sample, extra\n");
        expectClosed(nullptr, "модуля extra нет на сервере");
    }
    configure(name_, "sample");
    const Result waiting = run({"run"}, &kExtra);
    EXPECT_TRUE(contains(waiting.output, name_ + ": закрыта, нужно обновление\n"))
        << waiting.output;
    const Result asked = run(update, &kExtra);
    EXPECT_EQ(asked.code, 1);
    EXPECT_TRUE(contains(asked.output, name_ + ": закрыта, модули будут выключены: extra\n"))
        << asked.output;
    EXPECT_TRUE(contains(asked.output, "данные в extra_card__deleted\n")) << asked.output;
    EXPECT_TRUE(contains(asked.output, "update-infobase " + name_ + " --allow-data-loss\n"))
        << asked.output;
    EXPECT_EQ(query(name_, "SELECT count(*) FROM extra_card"), "1");

    // Выключить модуль можно и тогда, когда на сервере его уже нет.
    const Result disabled = run(confirm, nullptr);
    EXPECT_EQ(disabled.code, 0) << disabled.output;
    EXPECT_TRUE(contains(disabled.output, "    модуль extra выключен\n")) << disabled.output;
    EXPECT_EQ(extraColumns(name_), "NULL");
    EXPECT_EQ(query(name_, "SELECT title FROM extra_card__deleted"), "Карта");
    EXPECT_EQ(run(update, &kExtra).output, name_ + ": готова\n");

    configure(name_, "sample, extra");
    EXPECT_EQ(run(update, &kExtra).code, 0);
    EXPECT_EQ(extraColumns(name_), "extra_discount");
    EXPECT_EQ(query(name_, "SELECT title FROM extra_card"), "Карта");
}

TEST(ConfiguredModules, ReadsFileAndNamesWrongLine) {
    std::istringstream text("# База заказчика\nmodules = trade,acme\n");
    EXPECT_EQ(parseInfobaseModules(text, "demo.conf"), (std::vector<std::string>{"trade", "acme"}));
    std::istringstream none("modules =\n");
    EXPECT_TRUE(parseInfobaseModules(none, "demo.conf").empty());
    const std::vector<std::pair<std::string, std::string>> wrong = {
        {"", "demo.conf: "},
        {"module = trade\n", "demo.conf:1: "},
        {"modules = trade acme\n", "demo.conf:1: "},
        {"\nmodules = trade, , acme\n", "demo.conf:2: "},
        {"modules = trade, trade\n", "demo.conf:1: "},
        {"modules = platform, trade\n", "demo.conf:1: "},
        {"modules = trade\nmodules = acme\n", "demo.conf:2: "},
    };
    for (const auto& [content, prefix] : wrong) {
        std::istringstream wrongText(content);
        try {
            parseInfobaseModules(wrongText, "demo.conf");
            ADD_FAILURE() << content;
        } catch (const SettingsError& error) {
            EXPECT_EQ(std::string(error.what()).rfind(prefix, 0), 0U) << error.what();
        }
    }
}
