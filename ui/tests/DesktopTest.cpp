#include "Desktop.hpp"

#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "SampleModules.hpp"
#include "TestDelivery.hpp"
#include "TestFolder.hpp"
#include "TestProxy.hpp"
#include "Waiting.hpp"
#include <platform/client/RestartCode.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Value.hpp>

#include <gtest/gtest.h>

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QString>
#include <QTimer>
#include <memory>
#include <string>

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

// На этом порту никто не слушает: посредник закрывает соединение с клиентом.
constexpr std::uint16_t kNobody = 1;

class DesktopTest : public InfobaseTest {
protected:
    // База с модулем sample и сервер с посредником перед ним.
    void startServer() {
        databases_ =
            std::make_unique<InfobaseManager>(manager(configurationOf(sampleModules().modules)));
        databases_->create(name_);
        databases_->setPassword(name_, "admin", "секрет");
        server_ = std::make_unique<RunningServer>(manager(configurationOf(sampleModules().modules)),
                                                  databases_->openAll(1));
        proxy_ = std::make_unique<TestProxy>(server_->port());
    }

    std::unique_ptr<Desktop> desktop() {
        auto result = std::make_unique<Desktop>(
            DesktopOptions{.address = proxy_->address(server_->address()),
                           .infobase = name_,
                           .login = "admin",
                           .drafts = drafts_.path()},
            loadForms(PLATFORM_TEST_MODULES), [this](int code) { finished_ = code; });
        result->start();
        return result;
    }

    static void type(Desktop& desktop, const QString& password) {
        desktop.dialog().findChild<QLineEdit*>(QStringLiteral("password"))->setText(password);
        desktop.dialog().findChild<QPushButton*>(QStringLiteral("primary"))->click();
    }

    static bool reaches(Desktop& desktop, SessionState state) {
        return waitFor([&] { return desktop.session().state() == state; });
    }

    // Цикл Qt не стоит: таймер тикает, пока клиент ждёт.
    static bool ticks() {
        int count = 0;
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, [&count] { ++count; });
        timer.start(5);
        return waitFor([&count] { return count >= 20; });
    }

    static std::string link(Desktop& desktop) {
        return desktop.window().findChild<QLabel*>(QStringLiteral("link"))->text().toStdString();
    }

    static std::string notes(Desktop& desktop) {
        std::string text;
        for (const QLabel* label : desktop.window().findChildren<QLabel*>(QStringLiteral("note"))) {
            text += label->text().toStdString();
        }
        return text;
    }

    // Новая единица с наименованием, не сохранённая.
    static RecordKey newUnit(Desktop& desktop, const std::string& title) {
        client::Workspace& workspace = desktop.session().workspace();
        const RecordKey key = workspace.create("sample_unit");
        workspace.edit(
            key, [&title](kernel::Record& record) { record.set("title", kernel::Value(title)); });
        return key;
    }

    static bool save(Desktop& desktop, const RecordKey& key) {
        client::Workspace& workspace = desktop.session().workspace();
        bool saved = false;
        workspace.save(key, [&saved](client::Result<protocol::SavedRecord> answer) {
            EXPECT_NO_THROW(answer.get());
            saved = true;
        });
        return waitFor([&saved] { return saved; });
    }

    client::test::TestFolder drafts_;
    std::unique_ptr<InfobaseManager> databases_;
    std::unique_ptr<RunningServer> server_;
    std::unique_ptr<TestProxy> proxy_;
    int finished_ = -1;
};

TEST_F(DesktopTest, SignsInAndKeepsEditOverLostConnection) {
    startServer();
    const std::unique_ptr<Desktop> app = desktop();
    type(*app, QStringLiteral("не тот"));
    ASSERT_TRUE(reaches(*app, SessionState::SignedOut));
    EXPECT_FALSE(app->session().message().empty());
    EXPECT_FALSE(app->window().isVisible());
    {
        SCOPED_TRACE("сервер молчит во время входа");
        proxy_->dropReplies();
        type(*app, QStringLiteral("секрет"));
        ASSERT_TRUE(ticks());
        EXPECT_EQ(app->session().state(), SessionState::SigningIn);
        proxy_->cut();
        ASSERT_TRUE(reaches(*app, SessionState::SignedOut));
    }
    type(*app, QStringLiteral("секрет"));
    ASSERT_TRUE(reaches(*app, SessionState::Online));
    EXPECT_TRUE(app->window().isVisible());
    EXPECT_FALSE(app->dialog().isVisible());
    EXPECT_EQ(app->window().windowTitle().toStdString(),
              "Platform — " + name_ + " — " + app->session().userName());
    EXPECT_EQ(link(*app), "Связь есть");
    // Модуль базы: его элемент в окне.
    EXPECT_NE(app->window().findChild<ModuleElement*>(), nullptr);

    const RecordKey unit = newUnit(*app, "кг");
    proxy_->connectTo(kNobody);
    proxy_->cut();
    ASSERT_TRUE(reaches(*app, SessionState::Reconnecting));
    EXPECT_TRUE(ticks());
    EXPECT_TRUE(app->dialog().isVisible());
    EXPECT_EQ(QApplication::activeModalWidget(), &app->dialog());
    EXPECT_EQ(link(*app), "Нет связи");
    proxy_->connectTo(server_->port());
    ASSERT_TRUE(reaches(*app, SessionState::Online));
    EXPECT_FALSE(app->dialog().isVisible());
    EXPECT_TRUE(app->session().workspace().isModified(unit));
    EXPECT_TRUE(save(*app, unit));
}

TEST_F(DesktopTest, AsksPasswordAgainAndRestartsForUpdatedServer) {
    startServer();
    {
        const std::unique_ptr<Desktop> app = desktop();
        type(*app, QStringLiteral("секрет"));
        ASSERT_TRUE(reaches(*app, SessionState::Online));

        proxy_->connectTo(kNobody);
        proxy_->cut();
        ASSERT_TRUE(reaches(*app, SessionState::Reconnecting));
        databases_->setPassword(name_, "admin", "другой");
        proxy_->connectTo(server_->port());
        ASSERT_TRUE(reaches(*app, SessionState::PasswordNeeded));
        type(*app, QStringLiteral("секрет"));
        EXPECT_EQ(app->session().state(), SessionState::SigningIn);
        ASSERT_TRUE(reaches(*app, SessionState::PasswordNeeded));
        // Связи снова нет: окно остаётся, вход можно повторить.
        proxy_->connectTo(kNobody);
        type(*app, QStringLiteral("другой"));
        ASSERT_TRUE(reaches(*app, SessionState::PasswordNeeded));
        proxy_->connectTo(server_->port());
        type(*app, QStringLiteral("другой"));
        ASSERT_TRUE(reaches(*app, SessionState::Online));

        newUnit(*app, "литр");
        const server::test::TestDelivery delivery;
        const RunningServer updated(manager(configurationOf(sampleModules().modules)), {}, {},
                                    nullptr, server_->certificate(),
                                    std::make_shared<const server::Delivery>(delivery.read()));
        proxy_->connectTo(updated.port());
        proxy_->cut();
        ASSERT_TRUE(reaches(*app, SessionState::RestartNeeded));
        app->dialog().findChild<QPushButton*>(QStringLiteral("primary"))->click();
        EXPECT_EQ(finished_, client::kRestartCode);
        proxy_->connectTo(server_->port());
    }
    const std::unique_ptr<Desktop> next = desktop();
    type(*next, QStringLiteral("другой"));
    ASSERT_TRUE(reaches(*next, SessionState::Online));
    // Название Record из модуля.
    EXPECT_EQ(notes(*next), "Осталось с прошлого запуска несохранённым: Единицы");
}

TEST_F(DesktopTest, RemembersConnectionAndLogin) {
    startServer();
    const client::test::TestFolder settings;
    const client::ServerAddress address = proxy_->address(server_->address());
    {
        client::ConnectionList list(settings.path());
        list.save({.name = "Б", .host = address.host, .port = address.port, .infobase = name_},
                  address.trustedCertificates);
        list.save({.name = "А", .host = address.host, .port = kNobody, .infobase = name_},
                  address.trustedCertificates);
    }
    const DesktopOptions options{.drafts = drafts_.path(), .connections = settings.path()};
    const auto run = [&] {
        auto result =
            std::make_unique<Desktop>(options, loadForms(PLATFORM_TEST_MODULES), [](int) {});
        result->start();
        return result;
    };
    {
        const std::unique_ptr<Desktop> app = run();
        auto* connections = app->dialog().findChild<QComboBox*>(QStringLiteral("connections"));
        app->dialog().findChild<QLineEdit*>(QStringLiteral("login"))->setText("admin");
        type(*app, QStringLiteral("секрет"));
        ASSERT_TRUE(waitFor([&] {
            return app->state() == SessionState::SignedOut && !app->session().message().empty();
        }));
        connections->setCurrentIndex(1);
        app->dialog().findChild<QLineEdit*>(QStringLiteral("login"))->setText("admin");
        type(*app, QStringLiteral("секрет"));
        ASSERT_TRUE(reaches(*app, SessionState::Online));
        EXPECT_FALSE(connections->isVisible());
    }
    const std::unique_ptr<Desktop> next = run();
    EXPECT_EQ(next->dialog()
                  .findChild<QComboBox*>(QStringLiteral("connections"))
                  ->currentText()
                  .toStdString(),
              "Б");
    EXPECT_EQ(next->dialog().findChild<QLineEdit*>(QStringLiteral("login"))->text().toStdString(),
              "admin");
    type(*next, QStringLiteral("секрет"));
    EXPECT_TRUE(reaches(*next, SessionState::Online));
}

} // namespace
} // namespace platform::ui
