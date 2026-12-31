#include "MainWindow.hpp"

#include <QLabel>
#include <QString>

namespace platform::ui {

MainWindow::MainWindow(std::string_view version) {
    setWindowTitle(QStringLiteral("Platform"));
    const QString text =
        tr("Версия клиента: %1")
            .arg(QString::fromUtf8(version.data(), static_cast<qsizetype>(version.size())));
    auto* label = new QLabel(text);
    label->setAlignment(Qt::AlignCenter);
    setCentralWidget(label);
    // Помещается на экране 1366×768.
    resize(960, 600);
}

} // namespace platform::ui
