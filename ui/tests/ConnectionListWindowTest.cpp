#include "ConnectionForm.hpp"
#include "Desktop.hpp"
#include "StubServer.hpp"
#include "TestFolder.hpp"
#include "Waiting.hpp"

#include <gtest/gtest.h>

#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QString>
#include <filesystem>
#include <string>

namespace platform::ui {
namespace {

using client::SessionState;
using client::test::StubReply;
using client::test::StubServer;
using client::test::TestFolder;
using test::waitFor;

std::string text(const QWidget& window, const char* label) {
    return window.findChild<QLabel*>(QString::fromLatin1(label))->text().toStdString();
}

void press(const QWidget& window, const char* button) {
    window.findChild<QPushButton*>(QString::fromLatin1(button))->click();
}

void fill(const QWidget& window, const char* field, const QString& value) {
    window.findChild<QLineEdit*>(QString::fromLatin1(field))->setText(value);
}

void picture(QWidget& window, const char* name) {
    const QString folder = QStringLiteral(PLATFORM_TEST_SCREENSHOTS);
    ASSERT_TRUE(QDir().mkpath(folder));
    EXPECT_TRUE(window.grab().save(folder + QLatin1Char('/') + QString::fromLatin1(name) +
                                   QStringLiteral(".png")));
}

// Заполняет открытую форму и сохраняет.
void submit(Desktop& desktop, const QString& name, const client::ServerAddress& address) {
    auto* form = desktop.dialog().findChild<ConnectionForm*>();
    ASSERT_NE(form, nullptr);
    fill(*form, "name", name);
    fill(*form, "host", QString::fromStdString(address.host));
    fill(*form, "port", QString::number(address.port));
    fill(*form, "certificate", QString::fromStdString(address.trustedCertificates));
    fill(*form, "infobase", QStringLiteral("demo"));
    press(*form, "save");
}

bool refused(Desktop& desktop) {
    fill(desktop.dialog(), "password", QStringLiteral("секрет"));
    press(desktop.dialog(), "primary");
    EXPECT_EQ(desktop.state(), SessionState::SigningIn);
    return waitFor([&] { return desktop.state() != SessionState::SigningIn; });
}

TEST(ConnectionListWindow, AddsChoosesAndRemoves) {
    const TestFolder folder;
    const StubServer older(StubReply::Refuse, "0.0.0-другая");
    const StubServer server(StubReply::Refuse);
    const DesktopOptions options{.connections = folder.path()};
    int finished = -1;
    Desktop desktop(options, loadForms(PLATFORM_TEST_MODULES),
                    [&finished](int code) { finished = code; });
    desktop.start();
    SessionDialog& dialog = desktop.dialog();
    auto* connections = dialog.findChild<QComboBox*>(QStringLiteral("connections"));
    auto* primary = dialog.findChild<QPushButton*>(QStringLiteral("primary"));
    EXPECT_TRUE(connections->isVisible());
    EXPECT_FALSE(primary->isEnabled());
    EXPECT_EQ(text(dialog, "message"), "Добавьте подключение.");
    picture(dialog, "connections-empty");

    press(dialog, "add");
    auto* form = dialog.findChild<ConnectionForm*>();
    ASSERT_NE(form, nullptr);
    press(*form, "save");
    // Ошибка видна, форма открыта.
    EXPECT_TRUE(form->isVisible());
    EXPECT_FALSE(text(*form, "error").empty());
    picture(*form, "connection-form");
    submit(desktop, QStringLiteral("Б: старый"), older.address());
    ASSERT_TRUE(waitFor([&] { return dialog.findChild<ConnectionForm*>() == nullptr; }));
    EXPECT_EQ(connections->count(), 1);
    EXPECT_TRUE(primary->isEnabled());

    press(dialog, "add");
    submit(desktop, QStringLiteral("А: рабочий"), server.address());
    ASSERT_TRUE(waitFor([&] { return dialog.findChild<ConnectionForm*>() == nullptr; }));
    ASSERT_EQ(connections->count(), 2);
    // Выбрано добавленное.
    EXPECT_EQ(connections->currentText().toStdString(), "А: рабочий");
    fill(dialog, "login", QStringLiteral("admin"));
    picture(dialog, "connections");

    // Заглушка на вход отвечает ошибкой.
    ASSERT_TRUE(refused(desktop));
    EXPECT_EQ(desktop.state(), SessionState::SignedOut);
    connections->setCurrentIndex(1);
    EXPECT_EQ(text(dialog, "message"), "");
    EXPECT_EQ(dialog.findChild<QLineEdit*>(QStringLiteral("password"))->text(), QString());
    // Сервер другой версии: причина в окне входа, список доступен.
    fill(dialog, "login", QStringLiteral("admin"));
    ASSERT_TRUE(refused(desktop));
    EXPECT_NE(text(dialog, "message"), "");
    EXPECT_TRUE(connections->isVisible());
    EXPECT_TRUE(connections->isEnabled());
    EXPECT_EQ(primary->text().toStdString(), "Войти");
    connections->setCurrentIndex(0);
    EXPECT_EQ(text(dialog, "message"), "");

    press(dialog, "edit");
    form = dialog.findChild<ConnectionForm*>();
    ASSERT_NE(form, nullptr);
    EXPECT_FALSE(form->findChild<QLabel*>(QStringLiteral("warning"))->isVisible());
    fill(*form, "infobase", QStringLiteral("other"));
    EXPECT_TRUE(form->findChild<QLabel*>(QStringLiteral("warning"))->isVisible());
    picture(*form, "connection-edit");
    form->reject();
    ASSERT_TRUE(waitFor([&] { return dialog.findChild<ConnectionForm*>() == nullptr; }));

    press(dialog, "remove");
    press(dialog, "confirm");
    EXPECT_EQ(connections->count(), 1);
    EXPECT_EQ(connections->currentText().toStdString(), "Б: старый");
    EXPECT_EQ(finished, -1);
}

// Подключение из аргументов в список не попадает и в окне не меняется.
TEST(ConnectionListWindow, ArgumentsHideList) {
    const TestFolder folder;
    const StubServer server(StubReply::Refuse);
    Desktop desktop({.address = server.address(), .infobase = "demo", .login = "admin"},
                    loadForms(PLATFORM_TEST_MODULES), [](int) {});
    desktop.start();
    EXPECT_FALSE(
        desktop.dialog().findChild<QComboBox*>(QStringLiteral("connections"))->isVisible());
    ASSERT_TRUE(refused(desktop));
    EXPECT_TRUE(std::filesystem::is_empty(folder.path()));
}

} // namespace
} // namespace platform::ui
