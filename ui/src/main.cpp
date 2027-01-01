#include "FormModules.hpp"
#include "MainWindow.hpp"
#include "Translations.hpp"
#include <platform/kernel/Version.hpp>
#include <platform/passport/ModuleLoader.hpp>

#include <QApplication>
#include <QtGlobal>

int main(int argc, char* argv[]) {
    QApplication application(argc, argv);
    if (!platform::ui::useRussian(application)) {
        qWarning("Нет перевода qtbase_ru: стандартные кнопки будут на английском");
    }
    const platform::ui::LoadedForms modules =
        platform::ui::loadForms(platform::passport::defaultModulesFolder());
    platform::ui::MainWindow window(platform::kernel::version());
    // Пока без входа и без базы: показываются элементы всех загруженных модулей.
    for (const platform::ui::ModuleForm& module : modules.forms) {
        window.addModuleElement(module.module, *module.forms);
    }
    for (const std::string& problem : modules.problems) {
        window.addWarning(problem);
    }
    window.show();
    return QApplication::exec();
}
