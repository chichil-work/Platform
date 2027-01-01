#include "FormModules.hpp"
#include "MainWindow.hpp"
#include "TestFolder.hpp"
#include <platform/client/ClientModules.hpp>

#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QPushButton>
#include <QStatusBar>
#include <QString>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace platform::ui {
namespace {

// Тексты предупреждений окна через "; ".
std::string warningsOf(const MainWindow& window) {
    std::string text;
    for (const QLabel* label : window.findChildren<QLabel*>(QStringLiteral("warning"))) {
        text += (text.empty() ? "" : "; ") + label->text().toStdString();
    }
    return text;
}

// Классы Qt платформы и модуля работают по разные стороны границы библиотек.
TEST(ModuleForms, ElementOfModuleLivesInPlatformWindow) {
    const LoadedForms loaded = loadForms(PLATFORM_TEST_MODULES);
    ASSERT_TRUE(loaded.problems.empty()) << loaded.problems.front().text;
    ASSERT_EQ(loaded.forms.size(), 1U);
    EXPECT_EQ(loaded.forms.front().module, "sample");

    MainWindow window("1.2.3");
    window.addModuleElement("sample", *loaded.forms.front().forms);
    window.show();
    const auto* element = window.findChild<ModuleElement*>();
    ASSERT_NE(element, nullptr);
    EXPECT_TRUE(element->isVisible());
    EXPECT_STREQ(element->metaObject()->className(), "platform::sample::SampleElement");
    auto* edit = element->findChild<QLineEdit*>();
    auto* button = element->findChild<QPushButton*>();
    ASSERT_NE(edit, nullptr);
    ASSERT_NE(button, nullptr);
    edit->setText(QStringLiteral("Чай"));
    button->click();
    EXPECT_EQ(window.statusBar()->currentMessage().toStdString(), "Модуль получил: Чай");
    EXPECT_TRUE(window.statusBar()->isVisible());

    // Чтобы снимок показал строку состояния уже на своём месте.
    QCoreApplication::processEvents();
    const QString folder = QStringLiteral(PLATFORM_TEST_SCREENSHOTS);
    ASSERT_TRUE(QDir().mkpath(folder));
    EXPECT_TRUE(window.grab().save(folder + QStringLiteral("/module-element.png")));
}

TEST(ModuleForms, FailedElementLeavesWindowWorking) {
    {
        SCOPED_TRACE("исключение из библиотеки модуля");
        const LoadedForms loaded = loadForms(PLATFORM_TEST_MODULES);
        ASSERT_EQ(loaded.forms.size(), 1U);
        QWidget parent;
        parent.setProperty("sampleFail", true);
        EXPECT_THROW(loaded.forms.front().forms->createElement(parent), std::runtime_error);
    }
    {
        SCOPED_TRACE("окно");
        class Failing final : public ModuleForms {
        public:
            ModuleElement* createElement(QWidget& parent) const override {
                new ModuleElement(&parent);
                throw std::runtime_error("не вышло");
            }
        };
        MainWindow window("1.2.3");
        window.addModuleElement("bad", Failing{});
        EXPECT_EQ(window.findChild<ModuleElement*>(), nullptr);
        EXPECT_EQ(warningsOf(window), "Модуль bad: элемент не создан: не вышло");
    }
}

// Чужой ключ клиентской части: её код не запускается, общая часть работает.
TEST(ModuleForms, ForeignClientKeyLeavesSharedPart) {
    const client::test::TestFolder folder;
    const std::filesystem::path module = folder.path() / "sample";
    std::filesystem::copy(std::filesystem::path(PLATFORM_TEST_MODULES) / "sample", module);
    std::string passport;
    {
        std::ifstream file(module / "module.conf");
        for (std::string line; std::getline(file, line);) {
            passport += (line.starts_with("client_key = ") ? "client_key = ui:00" : line) + "\n";
        }
    }
    std::ofstream(module / "module.conf") << passport;

    const LoadedForms loaded = loadForms(folder.path());
    EXPECT_TRUE(loaded.forms.empty());
    ASSERT_EQ(loaded.problems.size(), 1U);
    EXPECT_NE(loaded.problems.front().text.find("Модуль sample: собран не с этой платформой: "),
              std::string::npos)
        << loaded.problems.front().text;
    const auto schema = client::schemaFrom(client::loadClientModules(folder.path()));
    EXPECT_NE(schema({"platform", "sample"}).find("sample_product"), nullptr);

    SCOPED_TRACE("не подошла и общая часть: клиент молчит (D-128)");
    passport.replace(passport.find("shared_key = "), 13, "shared_key = kernel:00 ");
    std::ofstream(module / "module.conf") << passport;
    const LoadedForms rejected = loadForms(folder.path());
    EXPECT_TRUE(rejected.forms.empty());
    EXPECT_TRUE(rejected.problems.empty());
}

} // namespace
} // namespace platform::ui
