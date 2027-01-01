#include "MainWindow.hpp"

#include <QLabel>
#include <QStatusBar>
#include <QString>
#include <QVBoxLayout>
#include <exception>
#include <memory>

namespace platform::ui {

MainWindow::MainWindow(std::string_view version) {
    setWindowTitle(QStringLiteral("Platform"));
    const QString text =
        tr("Версия клиента: %1")
            .arg(QString::fromUtf8(version.data(), static_cast<qsizetype>(version.size())));
    auto* central = new QWidget;
    content_ = new QVBoxLayout(central);
    auto* label = new QLabel(text);
    label->setAlignment(Qt::AlignCenter);
    content_->addWidget(label);
    setCentralWidget(central);
    // Сразу, чтобы первое сообщение модуля не сдвигало окно.
    link_ = new QLabel;
    link_->setObjectName(QStringLiteral("link"));
    statusBar()->addPermanentWidget(link_);
    // Помещается на экране 1366×768.
    resize(960, 600);
}

void MainWindow::addModuleElement(const std::string& module, const ModuleForms& forms) {
    // Всё, что модуль успел создать до исключения, удаляется вместе с обёрткой.
    auto holder = std::make_unique<QWidget>();
    auto* layout = new QVBoxLayout(holder.get());
    const QString name = QString::fromStdString(module);
    try {
        ModuleElement* element = forms.createElement(*holder);
        if (element == nullptr) {
            addWarning(tr("Модуль %1: элемент не создан").arg(name).toStdString());
            return;
        }
        layout->addWidget(element);
        connect(element, &ModuleElement::messagePosted, this,
                [this](const QString& text) { statusBar()->showMessage(text); });
    } catch (const std::exception& error) {
        addWarning(tr("Модуль %1: элемент не создан: %2")
                       .arg(name, QString::fromUtf8(error.what()))
                       .toStdString());
        return;
    }
    content_->addWidget(holder.release());
}

void MainWindow::addNote(const QString& text) {
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("note"));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    content_->addWidget(label);
}

void MainWindow::showLink(const QString& text) {
    link_->setText(text);
}

void MainWindow::addWarning(const std::string& text) {
    auto* label = new QLabel(QString::fromStdString(text));
    label->setObjectName(QStringLiteral("warning"));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    content_->addWidget(label);
}

} // namespace platform::ui
