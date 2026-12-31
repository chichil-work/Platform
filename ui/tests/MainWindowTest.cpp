#include "MainWindow.hpp"

#include "Translations.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFontMetrics>
#include <QLabel>
#include <QPushButton>
#include <QString>

namespace platform::ui {
namespace {

TEST(MainWindow, ShowsVersionInRussian) {
    auto* application = qobject_cast<QApplication*>(QCoreApplication::instance());
    ASSERT_NE(application, nullptr);
    ASSERT_TRUE(useRussian(*application));
    const QDialogButtonBox buttons(QDialogButtonBox::Cancel);
    const QPushButton* cancel = buttons.button(QDialogButtonBox::Cancel);
    ASSERT_NE(cancel, nullptr);
    EXPECT_EQ(cancel->text().remove(u'&').toStdString(), "Отмена");

    MainWindow window("1.2.3");
    window.show();
    const auto* label = window.findChild<QLabel*>();
    ASSERT_NE(label, nullptr);
    EXPECT_TRUE(label->isVisible());
    EXPECT_EQ(label->text().toStdString(), "Версия клиента: 1.2.3");
    EXPECT_TRUE(QFontMetrics(label->font()).inFont(QChar(u'Ж')));

    // Для просмотра глазами, с образцом не сравнивается (D-151).
    const QString folder = QStringLiteral(PLATFORM_TEST_SCREENSHOTS);
    ASSERT_TRUE(QDir().mkpath(folder));
    EXPECT_TRUE(window.grab().save(folder + QStringLiteral("/main-window.png")));
}

} // namespace
} // namespace platform::ui
