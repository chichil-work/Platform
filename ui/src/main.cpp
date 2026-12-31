#include "MainWindow.hpp"
#include "Translations.hpp"
#include <platform/kernel/Version.hpp>

#include <QApplication>
#include <QtGlobal>

int main(int argc, char* argv[]) {
    QApplication application(argc, argv);
    if (!platform::ui::useRussian(application)) {
        qWarning("Нет перевода qtbase_ru: стандартные кнопки будут на английском");
    }
    platform::ui::MainWindow window(platform::kernel::version());
    window.show();
    return QApplication::exec();
}
