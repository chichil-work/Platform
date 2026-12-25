#include "CommandLine.hpp"

#include "BackgroundRun.hpp"
#include "BackupFile.hpp"
#include "InfobaseTest.hpp"
#include "TestFolder.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/SchemaBuilder.hpp>
#include <platform/kernel/Version.hpp>

#include <gtest/gtest.h>
#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using platform::kernel::FieldSet;
using platform::kernel::FieldType;
using platform::server::BackupContents;
using platform::server::BackupError;
using platform::server::InfobaseManager;
using platform::server::OpenedInfobases;
using platform::server::readBackup;
using platform::server::runCommand;
using platform::server::RunEnvironment;
using platform::server::runInBackground;
using platform::server::test::InfobaseTest;
using platform::server::test::TestFolder;
using platform::storage::DatabaseEngine;
using platform::storage::DatabaseServer;

using namespace std::chrono_literals;

namespace {

struct Result {
    int code = 0;
    std::string output;
    std::string errors;
};

Result run(const std::vector<std::string>& arguments, InfobaseManager manager,
           const RunEnvironment& environment = {}) {
    std::ostringstream output;
    std::ostringstream errors;
    const int code = runCommand(arguments, manager, output, errors, environment);
    return {code, output.str(), errors.str()};
}

// Для команд, которые не должны обращаться к базе.
InfobaseManager unavailable() {
    return InfobaseManager(DatabaseServer::create(DatabaseEngine::PostgreSql, "host=/nonexistent"),
                           {platform::kernel::SchemaBuilder().build(), {}});
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

sigset_t blockSigterm() {
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &signals, nullptr);
    return signals;
}

// firstVersion() и модуль заказчика acme: свой Record и поле в чужом.
platform::kernel::Schema withAcme() {
    platform::kernel::SchemaBuilder builder;
    platform::kernel::addModule(builder, platform::kernel::PlatformModule());
    builder.addModule({"trade", {"platform"}});
    builder.addRecord("trade", {"trade_product", FieldSet({{"title", FieldType::text()},
                                                           {"price", FieldType::decimal(15, 2)}})});
    builder.addModule({"acme", {"trade"}});
    builder.addRecord("acme", {"acme_card", FieldSet({{"title", FieldType::text()}})});
    builder.extendRecord("acme", "trade_product", {{"acme_discount", FieldType::decimal(5, 2)}});
    return std::move(builder).build();
}

// Карточка acme от имени Системы.
constexpr const char* kInsertCard =
    "INSERT INTO acme_card (id, version, deleted, created_by, created_at, updated_by, "
    "updated_at, title) VALUES ('00000000-0000-7000-8000-000000000002', 1, false, "
    "'00000000-0000-8000-8000-000000000003', now(), "
    "'00000000-0000-8000-8000-000000000003', now(), 'Карта')";

} // namespace

TEST(CommandLine, WorksWithoutDatabase) {
    {
        SCOPED_TRACE("справка");
        for (const std::vector<std::string>& arguments :
             {std::vector<std::string>{}, std::vector<std::string>{"help"}}) {
            const Result result = run(arguments, unavailable());
            EXPECT_EQ(result.code, 0);
            EXPECT_TRUE(contains(result.output, "create-infobase"));
        }
    }
    {
        SCOPED_TRACE("неверные команды");
        const std::vector<std::vector<std::string>> wrong = {
            {"unknown"},
            {"create-infobase"},
            {"create-infobase", "a", "b"},
            {"create-infobase", "a", "--locale"},
            {"run", "a"},
            {"status", "a"},
            {"stop", "a"},
            {"update-infobase", "a", "--force"},
            {"purge-deleted", "a", "--force"},
            {"deleted-columns"},
            {"move-column", "a", "t", "c"},
            {"move-column", "a", "t", "c", "f", "--force"},
            {"move-column", "a", "t", "c", "f", "--overwrite", "--overwrite"},
            {"add-demo-data"},
            {"add-demo-data", "a", "b"},
            {"drop-infobase"},
            {"drop-infobase", "a", "--force"},
            {"backup-infobase", "a"},
            {"backup-infobase", "a", "f", "--force"},
            {"restore-infobase", "a"},
            {"restore-infobase", "a", "f", "--force"},
            {"set-password", "a"},
            {"set-password", "a", "b", "c"},
            {"remove-module"},
            {"remove-module", "a"},
            {"remove-module", "a", "--allow-data-loss"},
            {"remove-module", "a", "--allow-data-loss", "m"},
            {"update-infobase", "--all", "a"},
        };
        for (const auto& arguments : wrong) {
            const Result result = run(arguments, unavailable());
            EXPECT_EQ(result.code, 1) << arguments[0];
            EXPECT_TRUE(contains(result.errors, "Неверная команда")) << arguments[0];
        }
    }
    {
        SCOPED_TRACE("база недоступна");
        const Result result = run({"update-infobase", "--all"}, unavailable());
        EXPECT_EQ(result.code, 1);
        EXPECT_FALSE(result.errors.empty());
    }
}

TEST_F(InfobaseTest, CommandsCreateAndListInfobases) {
    const std::string second = name_ + "b";
    const std::vector<std::string> updateAll = {"update-infobase", "--all"};
    EXPECT_TRUE(contains(run(updateAll, manager(firstVersion())).output, "Информационных баз нет"));

    const std::vector<std::string> createSecond = {"create-infobase", second, "--locale", "en-US"};
    EXPECT_EQ(run(createSecond, manager(firstVersion())).code, 0);
    EXPECT_EQ(run({"create-infobase", name_}, manager(firstVersion())).code, 0);
    EXPECT_EQ(run({"list-infobases"}, manager(firstVersion())).output,
              name_ + " (ru-RU)\n" + second + " (en-US)\n");
    // Правила сортировки ICU, а не те, с которыми установлен PostgreSQL (D-069).
    EXPECT_EQ(query(name_, "SELECT datlocprovider FROM pg_database "
                           "WHERE datname = current_database()"),
              "i");
    EXPECT_EQ(query(name_, "SELECT count(*) FROM trade_product"), "0");
    EXPECT_EQ(query(second, "SELECT count(*) FROM trade_product"), "0");

    EXPECT_EQ(run(updateAll, manager(firstVersion())).output,
              name_ + ": готова\n" + second + ": готова\n");
    EXPECT_EQ(run({"create-infobase", name_}, manager(firstVersion())).code, 1);

    // Первая база пропала из СУБД: остальные обновляются.
    server()->dropDatabase("infobase_" + name_);
    const Result partial = run(updateAll, manager(firstVersion()));
    EXPECT_EQ(partial.code, 1);
    EXPECT_TRUE(contains(partial.output, name_ + ": закрыта, реорганизация не удалась"))
        << partial.output;
    EXPECT_TRUE(contains(partial.output, second + ": готова\n")) << partial.output;
}

// Удаление в два шага, либо всё, либо ничего; открытую базу не удаляет (D-074).
TEST_F(InfobaseTest, DropInfobaseAsksAndKeepsOpenOne) {
    manager().create(name_);
    const std::string database = "infobase_" + name_;
    const std::vector<std::string> drop = {"drop-infobase", name_, "--allow-data-loss"};

    const Result asked = run({"drop-infobase", name_}, manager());
    EXPECT_EQ(asked.code, 0);
    EXPECT_TRUE(contains(asked.output, name_ + ": будет удалена безвозвратно\n    данные базы, "))
        << asked.output;
    EXPECT_TRUE(contains(asked.output, "drop-infobase " + name_ + " --allow-data-loss"))
        << asked.output;
    EXPECT_TRUE(server()->databaseExists(database));

    {
        const OpenedInfobases opened = manager().openAll(1);
        const Result busy = run(drop, manager());
        EXPECT_EQ(busy.code, 1);
        EXPECT_TRUE(contains(busy.errors, "занята работающим сервером")) << busy.errors;
    }
    {
        // Подключение без блокировки, как у psql: отказывает PostgreSQL (ждёт его 5 секунд).
        const auto other = server()->connect(database);
        const Result inUse = run(drop, manager());
        EXPECT_EQ(inUse.code, 1);
        EXPECT_TRUE(contains(inUse.errors, "открыта другими программами")) << inUse.errors;
        EXPECT_TRUE(contains(inUse.errors, "  platform_server, процесс ")) << inUse.errors;
    }
    EXPECT_TRUE(server()->databaseExists(database));
    EXPECT_EQ(manager().list().size(), 1U);

    EXPECT_EQ(run(drop, manager()).output, "Информационная база " + name_ + " удалена\n");
    EXPECT_FALSE(server()->databaseExists(database));
    EXPECT_TRUE(manager().list().empty());

    // Самой базы в СУБД уже нет: из списка убирается только имя.
    manager().create(name_);
    server()->dropDatabase(database);
    EXPECT_TRUE(contains(run({"drop-infobase", name_}, manager()).output, "только имя"));
    EXPECT_EQ(run(drop, manager()).code, 0);
    EXPECT_TRUE(manager().list().empty());
}

// Копия открытой базы: файл только для владельца, паспорт и строки читаются, прежняя копия не
// перезаписывается, обрезанная и испорченная копии не читаются.
TEST_F(InfobaseTest, BackupInfobaseWritesCheckedFile) {
    namespace fs = std::filesystem;
    manager(firstVersion()).create(name_);
    addBolt(name_);
    const fs::path directory = fs::temp_directory_path() / name_;
    fs::create_directories(directory);
    const fs::path file = directory / "copy.backup";
    const std::vector<std::string> backup = {"backup-infobase", name_, file.string()};
    {
        const OpenedInfobases opened = manager(firstVersion()).openAll(1);
        ASSERT_EQ(opened.infobases.size(), 1U);
        const Result made = run(backup, manager(firstVersion()));
        EXPECT_EQ(made.code, 0) << made.errors;
        EXPECT_TRUE(contains(made.output, "записана в " + file.string())) << made.output;
    }
    EXPECT_FALSE(fs::exists(file.string() + ".part"));
    EXPECT_EQ(fs::status(file).permissions() & fs::perms::all,
              fs::perms::owner_read | fs::perms::owner_write);

    std::vector<std::string> titles;
    const BackupContents contents =
        readBackup(file, [&](const platform::storage::TableDefinition& table,
                             const std::vector<platform::storage::ValueRow>& rows) {
            if (table.name != "trade_product") {
                return;
            }
            for (std::size_t i = 0; i < table.columns.size(); ++i) {
                if (table.columns[i].name == "title") {
                    for (const platform::storage::ValueRow& row : rows) {
                        titles.push_back(std::get<std::string>(row.at(i)));
                    }
                }
            }
        });
    EXPECT_EQ(contents.header.infobase, name_);
    EXPECT_EQ(contents.header.locale, "ru-RU");
    EXPECT_EQ(contents.header.sourceEngine, "postgresql");
    EXPECT_EQ(contents.header.platformVersion, platform::kernel::version());
    EXPECT_FALSE(contents.header.modules.empty());
    EXPECT_EQ(titles, std::vector<std::string>{"Болт"});
    EXPECT_EQ(contents.bytes, fs::file_size(file));

    const Result again = run(backup, manager(firstVersion()));
    EXPECT_EQ(again.code, 1);
    EXPECT_TRUE(contains(again.errors, "уже есть")) << again.errors;
    EXPECT_NO_THROW(readBackup(file));

    std::string bytes(fs::file_size(file), '\0');
    std::ifstream input(file, std::ios::binary);
    input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    const auto damaged = [&](const std::string& content) {
        const fs::path path = directory / "damaged.backup";
        std::ofstream(path, std::ios::binary | std::ios::trunc) << content;
        EXPECT_THROW(readBackup(path), BackupError);
    };
    damaged(bytes.substr(0, bytes.size() - 10));
    std::string flipped = bytes;
    flipped[flipped.size() / 2] = static_cast<char>(flipped[flipped.size() / 2] ^ 0x55);
    damaged(flipped);
    damaged("не копия");
    fs::remove_all(directory);
}

// Восстановление под новым именем и с заменой: замена ждёт подтверждения, не трогает открытую базу
// и при повреждённой копии оставляет прежние данные.
TEST_F(InfobaseTest, RestoreInfobaseCreatesAndReplaces) {
    namespace fs = std::filesystem;
    manager(firstVersion()).create(name_);
    addBolt(name_);
    const fs::path directory = fs::temp_directory_path() / name_;
    fs::create_directories(directory);
    const fs::path file = directory / "copy.backup";
    manager(firstVersion()).backup(name_, file);
    const auto title = [this](const std::string& infobase) {
        return query(infobase, "SELECT title FROM trade_product");
    };

    const std::string restored = name_ + "_copy";
    const Result created =
        run({"restore-infobase", restored, file.string()}, manager(firstVersion()));
    EXPECT_EQ(created.code, 0) << created.errors;
    EXPECT_TRUE(contains(created.output, "восстановлена из")) << created.output;
    EXPECT_TRUE(contains(created.output, restored + ": готова")) << created.output;
    // Таблицы и индексы восстановлены такими, какими были: перестраивать нечего.
    EXPECT_FALSE(contains(created.output, "изменена колонка")) << created.output;
    EXPECT_EQ(title(restored), "Болт");
    EXPECT_EQ(manager().list().size(), 2U);

    execute(name_, "UPDATE trade_product SET title = 'Винт'");
    const std::vector<std::string> replace = {"restore-infobase", name_, file.string(),
                                              "--allow-data-loss"};
    const Result asked = run({"restore-infobase", name_, file.string()}, manager(firstVersion()));
    EXPECT_EQ(asked.code, 0);
    EXPECT_TRUE(contains(asked.output, "будут заменены")) << asked.output;
    EXPECT_TRUE(contains(asked.output, "--allow-data-loss")) << asked.output;
    {
        const OpenedInfobases opened = manager(firstVersion()).openAll(1);
        const Result busy = run(replace, manager(firstVersion()));
        EXPECT_EQ(busy.code, 1);
        EXPECT_TRUE(contains(busy.errors, "занята работающим сервером")) << busy.errors;
    }
    const fs::path damaged = directory / "damaged.backup";
    fs::copy_file(file, damaged);
    fs::resize_file(damaged, fs::file_size(file) - 10);
    EXPECT_EQ(run({"restore-infobase", name_, damaged.string(), "--allow-data-loss"},
                  manager(firstVersion()))
                  .code,
              1);
    EXPECT_EQ(title(name_), "Винт");

    const Result replaced = run(replace, manager(firstVersion()));
    EXPECT_EQ(replaced.code, 0) << replaced.errors;
    EXPECT_TRUE(contains(replaced.output, "заменена копией")) << replaced.output;
    EXPECT_EQ(title(name_), "Болт");
    EXPECT_EQ(manager().list().size(), 2U);
    EXPECT_EQ(query(name_, "SELECT count(*) FROM pg_database WHERE datname LIKE "
                           "'infobase\\_restore\\_%'"),
              "0");
    fs::remove_all(directory);
}

// "12.50" в строку из трёх символов не помещается.
TEST_F(InfobaseTest, TypeChangeWaitsForConfirmation) {
    manager(firstVersion()).create(name_);
    addBolt(name_);
    const auto shortPrice =
        productSchema({{"title", FieldType::text()}, {"price", FieldType::string(3)}});

    const Result started = run({"update-infobase", "--all"}, manager(shortPrice));
    EXPECT_EQ(started.code, 1);
    EXPECT_TRUE(contains(started.output, "trade_product.price: значений: 1, прежние в "
                                         "trade_product.price__deleted"))
        << started.output;
    const std::string confirmation = "update-infobase " + name_ + " --allow-data-loss";
    EXPECT_TRUE(contains(started.output, confirmation)) << started.output;

    EXPECT_EQ(run({"update-infobase", name_}, manager(shortPrice)).code, 1);
    EXPECT_EQ(query(name_, "SELECT price FROM trade_product"), "12.50");

    const Result confirmed =
        run({"update-infobase", name_, "--allow-data-loss"}, manager(shortPrice));
    EXPECT_EQ(confirmed.code, 0);
    EXPECT_TRUE(contains(confirmed.output, "Изменены значения")) << confirmed.output;
    // Число, которое в строку не помещается, не обрезается: колонка пустеет, прежнее - в копии.
    EXPECT_EQ(query(name_, "SELECT coalesce(price, '-') || ' ' || price__deleted "
                           "FROM trade_product"),
              "- 12.50");
    EXPECT_TRUE(
        contains(run({"update-infobase", name_}, manager(shortPrice)).output, name_ + ": готова"));
}

// Значения удалённой колонки: посмотреть, перенести в новое поле, удалить окончательно.
TEST_F(InfobaseTest, DeletedColumnMovesThenPurges) {
    manager(firstVersion()).create(name_);
    addBolt(name_);
    const auto cost =
        productSchema({{"title", FieldType::text()}, {"cost", FieldType::decimal(15, 2)}});
    EXPECT_EQ(run({"purge-deleted", name_}, manager(cost)).output,
              name_ + ": удалённых данных нет\n");
    // Таблицы меняет только update-infobase (D-084).
    const Result early = run({"deleted-columns", name_}, manager(cost));
    EXPECT_EQ(early.code, 1);
    EXPECT_TRUE(contains(early.output, "нужно обновление")) << early.output;
    EXPECT_EQ(query(name_, "SELECT price FROM trade_product"), "12.50");
    EXPECT_EQ(run({"update-infobase", name_}, manager(cost)).code, 0);

    const Result listed = run({"deleted-columns", name_}, manager(cost));
    EXPECT_EQ(listed.code, 0);
    EXPECT_TRUE(contains(listed.output, "trade_product.price__deleted (было price), значений: 1"))
        << listed.output;
    EXPECT_TRUE(contains(listed.output, "cost: пусто")) << listed.output;
    const std::vector<std::string> move = {"move-column", name_, "trade_product", "price__deleted",
                                           "cost"};
    EXPECT_TRUE(contains(listed.output, "move-column " + name_ +
                                            " trade_product price__deleted "
                                            "cost"))
        << listed.output;

    const Result asked = run(move, manager(cost));
    EXPECT_EQ(asked.code, 0);
    EXPECT_TRUE(contains(asked.output, "перенесутся как есть: 1")) << asked.output;
    EXPECT_EQ(query(name_, "SELECT cost FROM trade_product"), "NULL");

    std::vector<std::string> confirmed = move;
    confirmed.emplace_back("--allow-data-loss");
    const Result moved = run(confirmed, manager(cost));
    EXPECT_EQ(moved.code, 0);
    EXPECT_TRUE(contains(moved.output, "перенесено значений: 1, изменено записей: 1"))
        << moved.output;
    EXPECT_EQ(query(name_, "SELECT cost || ' ' || version FROM trade_product"), "12.50 2");
    EXPECT_EQ(query(name_, "SELECT count(*) FROM platform_change_value WHERE column_name = 'cost'"),
              "1");

    const Result again = run(move, manager(cost));
    EXPECT_TRUE(contains(again.output, "поле уже заполнено, не трогается: 1")) << again.output;
    EXPECT_TRUE(contains(again.output, "Переносить нечего")) << again.output;

    execute(name_, "UPDATE trade_product SET cost = 99");
    std::vector<std::string> overwrite = move;
    overwrite.emplace_back("--overwrite");
    const Result overwriteAsked = run(overwrite, manager(cost));
    EXPECT_TRUE(contains(overwriteAsked.output, "из них перезапишут заполненное поле: 1"))
        << overwriteAsked.output;
    overwrite.emplace_back("--allow-data-loss");
    EXPECT_EQ(run(overwrite, manager(cost)).code, 0);
    EXPECT_EQ(query(name_, "SELECT cost || ' ' || version FROM trade_product"), "12.50 3");

    const Result purgeAsked = run({"purge-deleted", name_}, manager(cost));
    EXPECT_EQ(purgeAsked.code, 0);
    EXPECT_TRUE(contains(purgeAsked.output, "колонка trade_product.price__deleted (было price)"))
        << purgeAsked.output;
    EXPECT_TRUE(contains(purgeAsked.output, "purge-deleted " + name_ + " --allow-data-loss"))
        << purgeAsked.output;
    EXPECT_EQ(query(name_, "SELECT price__deleted FROM trade_product"), "12.50");
    const Result purged = run({"purge-deleted", name_, "--allow-data-loss"}, manager(cost));
    EXPECT_EQ(purged.code, 0);
    EXPECT_TRUE(contains(purged.output, "удалено окончательно")) << purged.output;
    EXPECT_EQ(query(name_, "SELECT count(*) FROM information_schema.columns "
                           "WHERE table_name = 'trade_product' AND column_name LIKE 'price%'"),
              "0");
}

// run таблицы не меняет: показывает, что сделает обновление, и базу не открывает (D-072).
TEST_F(InfobaseTest, RunWaitsForUpdateThenHoldsInfobase) {
    manager(firstVersion()).create(name_);
    const auto second = productSchema({{"title", FieldType::text()},
                                       {"price", FieldType::decimal(15, 2)},
                                       {"note", FieldType::text()}});
    const RunEnvironment stopAtOnce{{}, [] {}};

    const Result started = run({"run"}, manager(second), stopAtOnce);
    EXPECT_EQ(started.code, 0) << started.errors;
    EXPECT_TRUE(contains(started.output, name_ + ": закрыта, нужно обновление\n"
                                                 "    добавлена колонка trade_product.note\n"))
        << started.output;
    EXPECT_TRUE(contains(started.output, "update-infobase --all\nСервер работает, открыто баз: 0"))
        << started.output;
    EXPECT_EQ(query(name_, "SELECT count(*) FROM information_schema.columns "
                           "WHERE table_name = 'trade_product' AND column_name = 'note'"),
              "0");

    const Result updated = run({"update-infobase", "--all"}, manager(second));
    EXPECT_EQ(updated.code, 0);
    EXPECT_EQ(updated.output, name_ + ": готова\n    добавлена колонка trade_product.note\n");
    EXPECT_EQ(run({"update-infobase", name_}, manager(second)).output, name_ + ": готова\n");

    // Открытую базу держит сервер.
    Result busy;
    Result other;
    Result status;
    const auto checkRunning = [&] {
        busy = run({"update-infobase", name_}, manager(second));
        other = run({"run"}, manager(second), {{}, [] {}});
        status = run({"status"}, manager(second));
    };

    const Result running = run({"run"}, manager(second), {{}, checkRunning});
    EXPECT_EQ(running.code, 0) << running.errors;
    EXPECT_TRUE(contains(running.output, name_ + ": готова\nСервер работает, открыто баз: 1"))
        << running.output;
    EXPECT_TRUE(contains(running.output, "Сеть выключена")) << running.output;
    EXPECT_TRUE(contains(running.output, "Сервер остановлен")) << running.output;
    EXPECT_EQ(busy.code, 1);
    EXPECT_TRUE(contains(busy.output, name_ + ": занята работающим сервером")) << busy.output;
    EXPECT_EQ(other.code, 1);
    EXPECT_EQ(status.code, 0);
    EXPECT_TRUE(contains(status.output, "Открытые базы: " + name_)) << status.output;
    EXPECT_TRUE(contains(other.errors, "держит процесс " + std::to_string(getpid())))
        << other.errors;

    EXPECT_EQ(run({"update-infobase", name_}, manager(second)).code, 0);
}

// Сервер уходит в фон, его видно по status и останавливают через stop (D-113).
TEST_F(InfobaseTest, ServerRunsInBackgroundUntilStopped) {
    const std::vector<std::string> stop = {"stop"};
    const Result nothing = run(stop, manager());
    EXPECT_EQ(nothing.code, 1);
    EXPECT_TRUE(contains(nothing.errors, "Сервер не запущен")) << nothing.errors;
    EXPECT_EQ(run({"status"}, manager()).code, 1);

    // Возвращает номер процесса сервера, который ушёл в фон.
    const TestFolder folder;
    const std::filesystem::path log = folder.path() / "logs" / "server.log";
    const auto start = [&](const std::function<void()>& waitForStop) {
        const pid_t parent = getpid();
        const int code = runInBackground(log, [&](const std::function<void()>& detach) {
            RunEnvironment environment;
            environment.waitForStop = waitForStop;
            environment.background = {log.string(), [&detach] {
                                          blockSigterm();
                                          detach();
                                      }};
            auto server = manager();
            return runCommand({"run"}, server, std::cout, std::cerr, environment);
        });
        if (getpid() != parent) {
            _exit(code);
        }
        EXPECT_EQ(code, 0);
        const auto server = manager().runningServer();
        return server ? server->id : 0;
    };
    const auto statusOf = [](pid_t child) {
        int status = 0;
        EXPECT_EQ(waitpid(child, &status, 0), child);
        return status;
    };
    {
        SCOPED_TRACE("сервер останавливается сам");
        const pid_t child = start([] {
            const sigset_t signals = blockSigterm();
            int received = 0;
            sigwait(&signals, &received);
        });
        ASSERT_GT(child, 0);
        const Result working = run({"status"}, manager());
        EXPECT_EQ(working.code, 0);
        EXPECT_TRUE(contains(working.output, "Журнал: " + log.string())) << working.output;
        const Result stopped = run(stop, manager());
        EXPECT_EQ(stopped.code, 0) << stopped.errors;
        EXPECT_TRUE(contains(stopped.output, "процесс " + std::to_string(child))) << stopped.output;
        const int status = statusOf(child);
        EXPECT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0) << status;
        std::ostringstream written;
        written << std::ifstream(log).rdbuf();
        EXPECT_TRUE(contains(written.str(), "Сервер работает")) << written.str();
        EXPECT_TRUE(contains(written.str(), "Сервер остановлен")) << written.str();
    }
    {
        SCOPED_TRACE("сервер завис");
        const pid_t child = start([] {
            while (true) {
                pause();
            }
        });
        ASSERT_GT(child, 0);
        RunEnvironment impatient;
        impatient.stopTimeout = 100ms;
        const Result hung = run(stop, manager(), impatient);
        EXPECT_EQ(hung.code, 1);
        EXPECT_TRUE(contains(hung.errors, "stop --force")) << hung.errors;
        const Result killed = run({"stop", "--force"}, manager());
        EXPECT_EQ(killed.code, 0) << killed.errors;
        const int status = statusOf(child);
        EXPECT_TRUE(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL) << status;
    }
}

// База без своего модуля не открывается и не перестраивается, остальные работают (D-089).
TEST_F(InfobaseTest, MissingModuleClosesInfobase) {
    manager(withAcme()).create(name_);
    addBolt(name_);
    execute(name_, "UPDATE trade_product SET acme_discount = 10");
    execute(name_, kInsertCard);
    const std::string second = name_ + "b";
    manager(firstVersion()).create(second);
    const std::string closed = name_ + ": закрыта, на сервере нет её модулей: acme";

    const Result started = run({"run"}, manager(firstVersion()), {{}, [] {}});
    EXPECT_EQ(started.code, 0) << started.errors;
    EXPECT_TRUE(contains(started.output, closed)) << started.output;
    EXPECT_TRUE(contains(started.output, second + ": готова")) << started.output;
    EXPECT_TRUE(contains(started.output, "открыто баз: 1")) << started.output;
    EXPECT_FALSE(contains(started.output, "update-infobase --all")) << started.output;

    const Result one = run({"update-infobase", name_}, manager(firstVersion()));
    EXPECT_EQ(one.code, 1);
    EXPECT_TRUE(contains(one.output, closed)) << one.output;
    const Result all = run({"update-infobase", "--all"}, manager(firstVersion()));
    EXPECT_EQ(all.code, 1);
    EXPECT_TRUE(contains(all.output, closed)) << all.output;
    EXPECT_TRUE(contains(all.output, second + ": готова")) << all.output;

    EXPECT_EQ(query(name_, "SELECT acme_discount FROM trade_product"), "10.00");
    EXPECT_EQ(query(name_, "SELECT count(*) FROM acme_card"), "1");
    const Result untouched = run({"update-infobase", name_}, manager(withAcme()));
    EXPECT_EQ(untouched.code, 0) << untouched.errors;
    EXPECT_EQ(untouched.output, name_ + ": готова\n");

    // Модуль убирается только явной командой, его данные становятся удалёнными и возвращаются
    // вместе с ним (D-050).
    const Result present = run({"remove-module", name_, "trade"}, manager(firstVersion()));
    EXPECT_EQ(present.code, 1);
    EXPECT_TRUE(contains(present.errors, "есть на сервере")) << present.errors;
    const Result unknown = run({"remove-module", name_, "beta"}, manager(firstVersion()));
    EXPECT_EQ(unknown.code, 1);
    EXPECT_TRUE(contains(unknown.errors, "нет модуля beta")) << unknown.errors;

    std::vector<std::string> remove = {"remove-module", name_, "acme"};
    const Result asked = run(remove, manager(firstVersion()));
    EXPECT_EQ(asked.code, 0) << asked.errors;
    for (const char* action :
         {"    удалена колонка trade_product.acme_discount, данные в acme_discount__deleted\n",
          "    удалена таблица acme_card, данные в acme_card__deleted\n",
          "    модуль acme убран из базы\n"}) {
        EXPECT_TRUE(contains(asked.output, action)) << asked.output;
    }
    EXPECT_TRUE(contains(asked.output, "remove-module " + name_ + " acme --allow-data-loss"))
        << asked.output;
    EXPECT_EQ(query(name_, "SELECT acme_discount FROM trade_product"), "10.00");

    remove.emplace_back("--allow-data-loss");
    const Result removed = run(remove, manager(firstVersion()));
    EXPECT_EQ(removed.code, 0) << removed.errors;
    EXPECT_TRUE(contains(removed.output, name_ + ": готова")) << removed.output;
    EXPECT_EQ(query(name_, "SELECT acme_discount__deleted FROM trade_product"), "10.00");
    EXPECT_EQ(query(name_, "SELECT count(*) FROM acme_card__deleted"), "1");
    EXPECT_TRUE(
        contains(run({"run"}, manager(firstVersion()), {{}, [] {}}).output, "открыто баз: 2"));

    const Result returned = run({"update-infobase", name_}, manager(withAcme()));
    EXPECT_EQ(returned.code, 0) << returned.output << returned.errors;
    EXPECT_EQ(query(name_, "SELECT acme_discount FROM trade_product"), "10.00");
    EXPECT_EQ(query(name_, "SELECT count(*) FROM acme_card"), "1");
}

TEST_F(InfobaseTest, SetPasswordCommand) {
    manager(firstVersion()).create(name_);
    RunEnvironment environment;
    environment.readPassword = [] { return std::string("секрет"); };

    Result result = run({"set-password", name_, "ADMIN"}, manager(firstVersion()), environment);
    EXPECT_EQ(result.code, 0) << result.errors;
    EXPECT_EQ(result.output, name_ + ": пароль пользователя «Администратор» задан\n");
    // Повторно - замена, а не вторая строка.
    EXPECT_EQ(run({"set-password", name_, "admin"}, manager(firstVersion()), environment).code, 0);
    EXPECT_EQ(query(name_, "SELECT count(*) FROM platform__password"), "1");
    EXPECT_EQ(query(name_, "SELECT left(hash, 7) FROM platform__password"), "scrypt$");

    result = run({"set-password", name_, "system"}, manager(firstVersion()), environment);
    EXPECT_EQ(result.code, 1);
    EXPECT_TRUE(contains(result.errors, "«Система» по сети не входит")) << result.errors;
    result = run({"set-password", name_, "nobody"}, manager(firstVersion()), environment);
    EXPECT_EQ(result.code, 1);
    EXPECT_TRUE(contains(result.errors, "нет пользователя с логином «nobody»")) << result.errors;
    environment.readPassword = [] { return std::string(); };
    result = run({"set-password", name_, "user"}, manager(firstVersion()), environment);
    EXPECT_EQ(result.code, 1);
    EXPECT_TRUE(contains(result.errors, "Пароль не может быть пустым")) << result.errors;
}
