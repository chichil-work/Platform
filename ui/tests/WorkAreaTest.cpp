#include "Desktop.hpp"
#include "FilterDialog.hpp"
#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "SampleModules.hpp"
#include "TestFolder.hpp"
#include "TestProxy.hpp"
#include "ValueFormat.hpp"
#include "Waiting.hpp"
#include <platform/kernel/PlatformRole.hpp>
#include <platform/kernel/PlatformUser.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Value.hpp>

#include <gtest/gtest.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QStatusBar>
#include <QString>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QTreeWidget>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace platform::ui {
namespace {

using client::RecordKey;
using client::SessionState;
using server::configurationOf;
using server::InfobaseManager;
using server::test::InfobaseTest;
using server::test::RunningServer;
using server::test::sampleModules;
using server::test::TestProxy;
using test::waitFor;

// Меню и вкладки вместе с сервером. Два окна одного пользователя - два его устройства.
class WorkAreaTest : public InfobaseTest {
protected:
    void SetUp() override {
        InfobaseTest::SetUp();
        databases_ =
            std::make_unique<InfobaseManager>(manager(configurationOf(sampleModules().modules)));
        databases_->create(name_);
        databases_->setPassword(name_, "admin", "секрет");
        databases_->setPassword(name_, "user", "пароль");
        server_ = std::make_unique<RunningServer>(manager(configurationOf(sampleModules().modules)),
                                                  databases_->openAll(1));
    }

    void TearDown() override {
        // Пока сервер подключён к базе, её не удалить.
        server_.reset();
        InfobaseTest::TearDown();
    }

    std::unique_ptr<Desktop> signIn(const std::string& login, const QString& password,
                                    const client::test::TestFolder& drafts,
                                    std::optional<client::ServerAddress> address = {}) {
        auto desktop = std::make_unique<Desktop>(
            DesktopOptions{.address = address.value_or(server_->address()),
                           .infobase = name_,
                           .login = login,
                           .drafts = drafts.path()},
            loadForms(PLATFORM_TEST_MODULES), [](int) {});
        desktop->start();
        desktop->dialog().findChild<QLineEdit*>(QStringLiteral("password"))->setText(password);
        desktop->dialog().findChild<QPushButton*>(QStringLiteral("primary"))->click();
        EXPECT_TRUE(waitFor([&] { return desktop->state() == SessionState::Online; }));
        return desktop;
    }

    static client::Workspace& workspace(Desktop& desktop) { return desktop.session().workspace(); }

    static QTabWidget* tabs(Desktop& desktop) {
        return desktop.window().findChild<QTabWidget*>(QStringLiteral("tabs"));
    }

    static QTreeWidget* menu(Desktop& desktop) {
        return desktop.window().findChild<QTreeWidget*>(QStringLiteral("catalog"));
    }

    static std::string tabText(Desktop& desktop, int index) {
        return tabs(desktop)->tabText(index).toStdString();
    }

    // Строка меню с этой картотекой, nullptr - её нет.
    static QTreeWidgetItem* row(Desktop& desktop, const char* record) {
        QTreeWidget* tree = menu(desktop);
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem* section = tree->topLevelItem(i);
            for (int j = 0; j < section->childCount(); ++j) {
                if (section->child(j)->data(0, Qt::UserRole).toString() == QLatin1String(record)) {
                    return section->child(j);
                }
            }
        }
        return nullptr;
    }

    // Как щелчок по строке меню.
    static void click(Desktop& desktop, const char* record) {
        ASSERT_TRUE(waitFor([&] { return row(desktop, record) != nullptr; }));
        Q_EMIT menu(desktop)->itemClicked(row(desktop, record), 0);
    }

    static void save(Desktop& desktop, const RecordKey& key) {
        bool saved = false;
        workspace(desktop).save(key, [&saved](client::Result<protocol::SavedRecord> answer) {
            EXPECT_NO_THROW(answer.get());
            saved = true;
        });
        ASSERT_TRUE(waitFor([&saved] { return saved; }));
    }

    static void rename(Desktop& desktop, const RecordKey& key, const std::string& title) {
        workspace(desktop).edit(
            key, [&title](kernel::Record& record) { record.set("title", kernel::Value(title)); });
    }

    static QTableView* rows(Desktop& desktop) {
        return desktop.window().findChild<QTableView*>(QStringLiteral("rows"));
    }

    // Первая колонка списка сверху вниз.
    static std::vector<std::string> names(Desktop& desktop) {
        std::vector<std::string> result;
        const QAbstractItemModel* model = rows(desktop)->model();
        for (int i = 0; i < model->rowCount(); ++i) {
            result.push_back(model->index(i, 0).data().toString().toStdString());
        }
        return result;
    }

    static bool shows(Desktop& desktop, const std::vector<std::string>& expected) {
        return waitFor([&] { return names(desktop) == expected; });
    }

    static RecordKey newUnit(Desktop& desktop, const std::string& title) {
        const RecordKey key = workspace(desktop).create("sample_unit");
        rename(desktop, key, title);
        save(desktop, key);
        workspace(desktop).close(key);
        return key;
    }

    client::test::TestFolder drafts_;
    client::test::TestFolder otherDrafts_;
    std::unique_ptr<InfobaseManager> databases_;
    std::unique_ptr<RunningServer> server_;
};

// Открытое на другом устройстве появляется в фоне и загружается, когда его выберут (D-150).
TEST_F(WorkAreaTest, SharesTabsBetweenDevices) {
    const std::unique_ptr<Desktop> here = signIn("admin", QStringLiteral("секрет"), drafts_);
    const std::unique_ptr<Desktop> there = signIn("admin", QStringLiteral("секрет"), otherDrafts_);
    click(*here, "sample_unit");
    ASSERT_EQ(tabs(*here)->count(), 1);
    EXPECT_EQ(tabText(*here, 0), "Единицы");

    client::Workspace& other = workspace(*there);
    const RecordKey unit = other.create("sample_unit");
    rename(*there, unit, "шт");
    save(*there, unit);
    const RecordKey bolt = other.create("sample_product");
    other.edit(bolt, [&unit](kernel::Record& record) {
        record.set("title", kernel::Value(std::string("Болт")));
        record.set("unit", kernel::Value(unit.id));
    });
    save(*there, bolt);

    client::Workspace& mine = workspace(*here);
    ASSERT_TRUE(waitFor([&] { return tabs(*here)->count() == 3; }));
    // Выбран по-прежнему список, записи не загружены, названия уже известны.
    EXPECT_EQ(tabs(*here)->currentIndex(), 0);
    EXPECT_TRUE(mine.opened().empty());
    const auto boltTab = [&] {
        for (int i = 0; i < tabs(*here)->count(); ++i) {
            if (tabText(*here, i).starts_with("Болт")) {
                return i;
            }
        }
        return -1;
    };
    ASSERT_TRUE(waitFor([&] { return boltTab() >= 0; }));
    tabs(*here)->setCurrentIndex(boltTab());
    ASSERT_TRUE(waitFor([&] { return mine.opened() == std::vector<RecordKey>{bolt}; }));

    // Закрыли там, а здесь правки: вкладка остаётся с пометкой и не закрывается.
    rename(*here, bolt, "Болт М8");
    other.close(bolt);
    ASSERT_TRUE(waitFor([&] {
        return boltTab() >= 0 && tabText(*here, boltTab()).find("закрыта") != std::string::npos;
    }));
    EXPECT_EQ(tabText(*here, boltTab()), "Болт М8 • (закрыта на другом устройстве)");
    const int count = tabs(*here)->count();
    Q_EMIT tabs(*here)->tabCloseRequested(boltTab());
    EXPECT_EQ(tabs(*here)->count(), count);
    EXPECT_TRUE(here->window().statusBar()->currentMessage().startsWith(
        QStringLiteral("В записи есть несохранённые правки")));

    const QString folder = QStringLiteral(PLATFORM_TEST_SCREENSHOTS);
    ASSERT_TRUE(QDir().mkpath(folder));
    EXPECT_TRUE(here->window().grab().save(folder + QStringLiteral("/work-area.png")));

    // Закрытие здесь закрывает и там.
    ASSERT_EQ(tabText(*here, 0), "Единицы");
    Q_EMIT tabs(*here)->tabCloseRequested(0);
    EXPECT_EQ(tabs(*here)->count(), count - 1);
    ASSERT_TRUE(waitFor([&] { return other.lists().empty(); }));
}

// Новая роль видна в меню без повторного входа (D-156).
TEST_F(WorkAreaTest, ShowsNewRoleWithoutSigningInAgain) {
    const std::unique_ptr<Desktop> admin = signIn("admin", QStringLiteral("секрет"), drafts_);
    const std::unique_ptr<Desktop> user = signIn("user", QStringLiteral("пароль"), otherDrafts_);
    ASSERT_TRUE(waitFor([&] { return menu(*user)->topLevelItemCount() == 1; }));
    EXPECT_EQ(menu(*user)->topLevelItem(0)->text(0).toStdString(), "Доступных картотек нет");

    client::Workspace& workspaceOfAdmin = workspace(*admin);
    const RecordKey role = workspaceOfAdmin.create(std::string(kernel::PlatformRole::kRecordName));
    workspaceOfAdmin.edit(role, [](kernel::Record& record) {
        record.set(kernel::PlatformRole::kName, std::string("Кладовщик"));
        kernel::Row& rights = record.tablePart(kernel::PlatformRole::kRights).addRow();
        rights.set(kernel::PlatformRole::kRecord, std::string("sample_unit"));
        rights.set(kernel::PlatformRole::kRead, true);
    });
    save(*admin, role);
    const RecordKey regular{std::string(kernel::PlatformUser::kRecordName), kernel::kRegularUserId};
    bool opened = false;
    workspaceOfAdmin.open(regular, [&opened](client::Result<void> answer) {
        EXPECT_NO_THROW(answer.get());
        opened = true;
    });
    ASSERT_TRUE(waitFor([&opened] { return opened; }));
    workspaceOfAdmin.edit(regular, [&role](kernel::Record& record) {
        record.tablePart(kernel::PlatformUser::kRoles)
            .addRow()
            .set(kernel::PlatformUser::kRole, role.id);
    });
    save(*admin, regular);

    // Переход в поиск перечитывает каталог.
    QEvent focus(QEvent::FocusIn);
    QApplication::sendEvent(user->window().findChild<QLineEdit*>(QStringLiteral("find")), &focus);
    ASSERT_TRUE(waitFor([&] { return row(*user, "sample_unit") != nullptr; }));
    EXPECT_EQ(row(*user, "sample_product"), nullptr);

    // Возвращение в окно - тоже.
    workspaceOfAdmin.edit(role, [](kernel::Record& record) {
        kernel::Row& rights = record.tablePart(kernel::PlatformRole::kRights).addRow();
        rights.set(kernel::PlatformRole::kRecord, std::string("sample_product"));
        rights.set(kernel::PlatformRole::kRead, true);
    });
    save(*admin, role);
    QEvent activated(QEvent::WindowActivate);
    QApplication::sendEvent(&user->window(), &activated);
    ASSERT_TRUE(waitFor([&] { return row(*user, "sample_product") != nullptr; }));
}

// Список читается, когда его вкладку выбрали, и сам видит чужие и свои сохранения (D-147).
TEST_F(WorkAreaTest, KeepsListFreshAndSelectionById) {
    TestProxy proxy(server_->port());
    const std::unique_ptr<Desktop> here =
        signIn("admin", QStringLiteral("секрет"), drafts_, proxy.address(server_->address()));
    const std::unique_ptr<Desktop> there = signIn("admin", QStringLiteral("секрет"), otherDrafts_);
    newUnit(*there, "кг");
    const RecordKey piece = newUnit(*there, "шт");
    click(*here, "sample_unit");
    // Новые сверху.
    ASSERT_TRUE(shows(*here, {"шт", "кг"}));
    rows(*here)->setCurrentIndex(rows(*here)->model()->index(1, 0));
    const auto current = [&] {
        return rows(*here)->currentIndex().siblingAtColumn(0).data().toString().toStdString();
    };
    {
        SCOPED_TRACE("сохранили на другом устройстве");
        newUnit(*there, "л");
        ASSERT_TRUE(shows(*here, {"л", "шт", "кг"}));
        EXPECT_EQ(current(), "кг");
    }
    {
        SCOPED_TRACE("своё сохранение");
        newUnit(*here, "м");
        ASSERT_TRUE(shows(*here, {"м", "л", "шт", "кг"}));
        EXPECT_EQ(current(), "кг");
    }
    {
        SCOPED_TRACE("изменили, пока связи не было");
        proxy.connectTo(1);
        proxy.cut();
        ASSERT_TRUE(waitFor([&] { return here->session().state() == SessionState::Reconnecting; }));
        newUnit(*there, "т");
        proxy.connectTo(server_->port());
        ASSERT_TRUE(shows(*here, {"т", "м", "л", "шт", "кг"}));
        EXPECT_EQ(current(), "кг");
    }

    const QString folder = QStringLiteral(PLATFORM_TEST_SCREENSHOTS);
    ASSERT_TRUE(QDir().mkpath(folder));
    EXPECT_TRUE(here->window().grab().save(folder + QStringLiteral("/list.png")));

    // Щелчок по заголовку сортирует, поиск и отбор сужают.
    Q_EMIT rows(*here)->horizontalHeader()->sectionClicked(0);
    ASSERT_TRUE(shows(*here, {"кг", "л", "м", "т", "шт"}));
    auto* search = here->window().findChild<QLineEdit*>(QStringLiteral("search"));
    search->setText(QStringLiteral("Ш"));
    ASSERT_TRUE(shows(*here, {"шт"}));
    search->clear();
    ASSERT_TRUE(shows(*here, {"кг", "л", "м", "т", "шт"}));

    here->window().findChild<QPushButton*>(QStringLiteral("filter"))->click();
    auto* dialog = here->window().findChild<FilterDialog*>();
    ASSERT_NE(dialog, nullptr);
    auto* field = dialog->findChild<QComboBox*>(QStringLiteral("field"));
    field->setCurrentIndex(field->findData(QStringLiteral("title")));
    auto* comparison = dialog->findChild<QComboBox*>(QStringLiteral("comparison"));
    comparison->setCurrentIndex(
        comparison->findData(static_cast<int>(kernel::Comparison::NotEqual)));
    dialog->findChild<QLineEdit*>(QStringLiteral("value"))->setText(QStringLiteral("л"));
    EXPECT_TRUE(dialog->grab().save(folder + QStringLiteral("/list-filter.png")));
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    ASSERT_TRUE(shows(*here, {"кг", "м", "т", "шт"}));

    // Enter открывает запись: вкладка появляется и выбрана.
    rows(*here)->setCurrentIndex(rows(*here)->model()->index(3, 0));
    ASSERT_EQ(rows(*here)->currentIndex().data().toString().toStdString(), "шт");
    const int count = tabs(*here)->count();
    Q_EMIT rows(*here)->activated(rows(*here)->currentIndex());
    ASSERT_TRUE(waitFor([&] { return tabs(*here)->count() == count + 1; }));
    ASSERT_TRUE(waitFor([&] { return tabText(*here, tabs(*here)->currentIndex()) == "шт"; }));
    EXPECT_TRUE(workspace(*here).record(piece).id() == piece.id);
}

// Выделение и место в списке из нескольких частей (D-147).
TEST_F(WorkAreaTest, KeepsPlaceInLongList) {
    execute(name_, "INSERT INTO sample_unit (id, version, deleted, created_by, created_at, "
                   "updated_by, updated_at, title) SELECT "
                   "('00000000-0000-7000-8000-' || lpad(to_hex(n), 12, '0'))::uuid, 1, false, "
                   "'00000000-0000-8000-8000-000000000003', "
                   "now() - n * interval '1 second', '00000000-0000-8000-8000-000000000003', "
                   "now(), 'Единица ' || n FROM generate_series(1, 250) AS n");
    const std::unique_ptr<Desktop> here = signIn("admin", QStringLiteral("секрет"), drafts_);
    const std::unique_ptr<Desktop> there = signIn("admin", QStringLiteral("секрет"), otherDrafts_);
    click(*here, "sample_unit");
    const auto loaded = [&] { return rows(*here)->model()->rowCount(); };
    const auto nameAt = [&](int row) {
        return rows(*here)->model()->index(row, 0).data().toString().toStdString();
    };
    const auto current = [&] {
        return rows(*here)->currentIndex().siblingAtColumn(0).data().toString().toStdString();
    };
    ASSERT_TRUE(waitFor([&] { return loaded() == 100; }));
    {
        SCOPED_TRACE("выделенная строка переехала в следующую часть");
        rows(*here)->setCurrentIndex(rows(*here)->model()->index(99, 0));
        ASSERT_TRUE(waitFor([&] { return loaded() == 200; }));
        ASSERT_EQ(current(), "Единица 100");
        newUnit(*there, "новая");
        ASSERT_TRUE(waitFor([&] { return nameAt(0) == "новая" && current() == "Единица 100"; }));
    }
    {
        SCOPED_TRACE("выделенную строку пометили на удаление");
        while (loaded() < 251) {
            const int before = loaded();
            rows(*here)->scrollToBottom();
            ASSERT_TRUE(waitFor([&] { return loaded() > before; }));
        }
        rows(*here)->setCurrentIndex(rows(*here)->model()->index(153, 0));
        rows(*here)->scrollTo(rows(*here)->model()->index(150, 0),
                              QAbstractItemView::PositionAtTop);
        const std::string top = nameAt(rows(*here)->rowAt(0));
        const std::string chosen = current();
        const RecordKey unit{"sample_unit",
                             kernel::Uuid::parse("00000000-0000-7000-8000-000000000099").value()};
        ASSERT_EQ(chosen, "Единица 153");
        bool opened = false;
        workspace(*there).open(unit, [&opened](client::Result<void> answer) {
            EXPECT_NO_THROW(answer.get());
            opened = true;
        });
        ASSERT_TRUE(waitFor([&] { return opened; }));
        workspace(*there).edit(unit, [](kernel::Record& record) { record.setDeleted(true); });
        save(*there, unit);
        ASSERT_TRUE(waitFor([&] { return loaded() == 250; }));
        EXPECT_FALSE(rows(*here)->currentIndex().isValid());
        EXPECT_EQ(nameAt(rows(*here)->rowAt(0)), top);
    }
}

// Замер на 100 000 записей, в обычный прогон не входит:
// platform_desktop_tests --gtest_also_run_disabled_tests --gtest_filter=*Measures*
TEST_F(WorkAreaTest, DISABLED_MeasuresHundredThousandRecords) {
    const std::unique_ptr<Desktop> here = signIn("admin", QStringLiteral("секрет"), drafts_);
    // Прямо в таблицу: через сервер набивать долго.
    execute(name_, "INSERT INTO sample_unit (id, version, deleted, created_by, created_at, "
                   "updated_by, updated_at, title) VALUES "
                   "('00000000-0000-7000-8000-000000000001', 1, false, "
                   "'00000000-0000-8000-8000-000000000003', now(), "
                   "'00000000-0000-8000-8000-000000000003', now(), 'шт')");
    execute(name_, "INSERT INTO sample_product (id, version, deleted, created_by, created_at, "
                   "updated_by, updated_at, title, unit) SELECT "
                   "('00000000-0000-7000-8000-' || lpad(to_hex(n + 10), 12, '0'))::uuid, 1, "
                   "false, '00000000-0000-8000-8000-000000000003', "
                   "now() - n * interval '1 second', '00000000-0000-8000-8000-000000000003', "
                   "now(), 'Товар ' || n, '00000000-0000-7000-8000-000000000001' "
                   "FROM generate_series(1, 100000) AS n");
    execute(name_, "ANALYZE");

    // Самая долгая пауза цикла событий: столько окно не отвечало.
    QElapsedTimer since;
    qint64 longest = 0;
    QTimer beat;
    QObject::connect(&beat, &QTimer::timeout,
                     [&] { longest = std::max(longest, since.restart()); });
    const auto measure = [&](const char* what, const auto& act, const auto& ready) {
        longest = 0;
        since.start();
        beat.start(1);
        QElapsedTimer timer;
        timer.start();
        act();
        ASSERT_TRUE(waitFor(ready));
        std::printf("%s: %lld ms, longest pause %lld ms\n", what,
                    static_cast<long long>(timer.elapsed()), static_cast<long long>(longest));
        beat.stop();
    };
    const auto loaded = [&] { return rows(*here)->model()->rowCount(); };
    measure(
        "first part", [&] { click(*here, "sample_product"); },
        [&] { return rows(*here) != nullptr && loaded() == 100; });
    for (const int target : {10'000, 30'000, 100'000}) {
        while (loaded() < target - 100) {
            const int before = loaded();
            rows(*here)->scrollToBottom();
            ASSERT_TRUE(waitFor([&] { return loaded() > before; }));
        }
        const std::string what = "part ending at " + std::to_string(target);
        measure(
            what.c_str(), [&] { rows(*here)->scrollToBottom(); },
            [&] { return loaded() >= target; });
    }
    const auto first = [&] {
        return rows(*here)->model()->index(0, 0).data().toString().toStdString();
    };
    rows(*here)->scrollToTop();
    measure(
        "own save shown at the top, 100000 rows loaded",
        [&] {
            client::Workspace& mine = workspace(*here);
            const RecordKey product = mine.create("sample_product");
            mine.edit(product, [](kernel::Record& record) {
                record.set("title", kernel::Value(std::string("Новый")));
                record.set(
                    "unit",
                    kernel::Value(
                        kernel::Uuid::parse("00000000-0000-7000-8000-000000000001").value()));
            });
            save(*here, product);
        },
        [&] { return first() == "Новый"; });
    measure(
        "sorted by title", [&] { Q_EMIT rows(*here)->horizontalHeader()->sectionClicked(0); },
        [&] { return loaded() == 100; });
    auto* search = here->window().findChild<QLineEdit*>(QStringLiteral("search"));
    measure(
        "contains, found nothing", [&] { search->setText(QStringLiteral("нет такого")); },
        [&] { return loaded() == 0; });
}

// Человеку значения показываются не так, как в консоли.
TEST(ValueFormat, ShowsAndReadsAsPeopleWrite) {
    EXPECT_EQ(shownValue(kernel::Value(true)).toStdString(), "Да");
    EXPECT_EQ(shownValue(kernel::Value(kernel::Decimal(150, 2))).toStdString(), "1,50");
    EXPECT_EQ(shownValue(kernel::Value()).toStdString(), "");
    const std::optional<kernel::Value> moment = parseLocalTime(QStringLiteral("29.12.2026 10:14"));
    ASSERT_TRUE(moment.has_value());
    EXPECT_EQ(shownValue(*moment).toStdString(), "29.12.2026 10:14");
    EXPECT_FALSE(parseLocalTime(QStringLiteral("вчера")).has_value());
}

} // namespace
} // namespace platform::ui
