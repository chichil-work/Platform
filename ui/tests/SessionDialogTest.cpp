#include "Desktop.hpp"
#include "TestCertificate.hpp"
#include "Waiting.hpp"

#include <gtest/gtest.h>

#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QString>
#include <QTimer>
#include <string>

namespace platform::ui {
namespace {

using client::SessionState;
using test::waitFor;

std::string messageOf(const SessionDialog& dialog) {
    return dialog.findChild<QLabel*>(QStringLiteral("message"))->text().toStdString();
}

void save(SessionDialog& dialog, const QString& name) {
    const QString folder = QStringLiteral(PLATFORM_TEST_SCREENSHOTS);
    ASSERT_TRUE(QDir().mkpath(folder));
    EXPECT_TRUE(dialog.grab().save(folder + QLatin1Char('/') + name + QStringLiteral(".png")));
}

// Сервера нет: причина в окне входа, окно не ждёт сеть, вход можно повторить. Подключение - из
// аргументов, поэтому списка подключений в окне нет.
TEST(SessionDialog, SignInWithoutServerCanBeRepeated) {
    const client::test::TestCertificate certificate;
    int finished = -1;
    // На порту 1 никто не слушает.
    Desktop desktop({.address = {"127.0.0.1", 1, certificate.certificateFile()},
                     .infobase = "demo",
                     .login = "admin"},
                    loadForms(PLATFORM_TEST_MODULES), [&finished](int code) { finished = code; });
    desktop.start();
    SessionDialog& dialog = desktop.dialog();
    auto* primary = dialog.findChild<QPushButton*>(QStringLiteral("primary"));
    EXPECT_TRUE(dialog.isVisible());
    EXPECT_FALSE(desktop.window().isVisible());
    EXPECT_FALSE(dialog.findChild<QComboBox*>(QStringLiteral("connections"))->isVisible());
    for (int attempt = 0; attempt < 2; ++attempt) {
        SCOPED_TRACE(attempt);
        primary->click();
        EXPECT_EQ(desktop.session().state(), SessionState::SigningIn);
        EXPECT_FALSE(primary->isEnabled());
        int ticks = 0;
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, [&ticks] { ++ticks; });
        timer.start(0);
        ASSERT_TRUE(waitFor(
            [&] { return desktop.session().state() == SessionState::SignedOut && ticks > 0; }));
        EXPECT_TRUE(primary->isEnabled());
        EXPECT_FALSE(messageOf(dialog).empty());
    }
    save(dialog, QStringLiteral("sign-in"));
    dialog.reject();
    EXPECT_EQ(finished, 0);
}

TEST(SessionDialog, ShowsWhatStateNeeds) {
    SessionDialog dialog;
    dialog.setLogin(QStringLiteral("admin"));
    auto* login = dialog.findChild<QLineEdit*>(QStringLiteral("login"));
    auto* password = dialog.findChild<QLineEdit*>(QStringLiteral("password"));
    auto* primary = dialog.findChild<QPushButton*>(QStringLiteral("primary"));
    int exits = 0;
    int restarts = 0;
    QObject::connect(&dialog, &SessionDialog::exitRequested, [&exits] { ++exits; });
    QObject::connect(&dialog, &SessionDialog::restartRequested, [&restarts] { ++restarts; });

    dialog.showState(SessionState::Reconnecting, true, QStringLiteral("Обрыв"), true);
    EXPECT_EQ(dialog.windowTitle().toStdString(), "Нет связи с сервером");
    EXPECT_EQ(messageOf(dialog),
              "Обрыв\nПодключаемся заново. Правки сохранены на этом компьютере.");
    EXPECT_FALSE(primary->isVisible());
    EXPECT_FALSE(password->isVisible());
    // Esc не делает ничего, крестик - выход. Главное окно без связи не открывается.
    dialog.reject();
    EXPECT_EQ(exits, 0);
    dialog.close();
    EXPECT_EQ(exits, 1);
    EXPECT_TRUE(dialog.isVisible());
    save(dialog, QStringLiteral("lost"));
    dialog.showState(SessionState::Reconnecting, true, QStringLiteral("Обрыв"), false);
    EXPECT_EQ(messageOf(dialog), "Обрыв\nПодключаемся заново.");

    dialog.showState(SessionState::PasswordNeeded, true, QStringLiteral("Неверный пароль"), true);
    EXPECT_TRUE(login->isReadOnly());
    EXPECT_TRUE(password->isVisible());
    EXPECT_TRUE(primary->isVisible());
    save(dialog, QStringLiteral("password"));

    dialog.showState(SessionState::RestartNeeded, true, QStringLiteral("Сервер обновили"), true);
    EXPECT_FALSE(password->isVisible());
    save(dialog, QStringLiteral("restart"));
    primary->click();
    EXPECT_EQ(restarts, 1);

    dialog.showState(SessionState::Online, true, {}, true);
    EXPECT_FALSE(dialog.isVisible());
}

} // namespace
} // namespace platform::ui
