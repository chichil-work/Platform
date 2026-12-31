#include "Translations.hpp"

#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>
#include <memory>

namespace platform::ui {

bool useRussian(QApplication& application) {
    QLocale::setDefault(QLocale(QLocale::Russian, QLocale::Russia));
    auto translator = std::make_unique<QTranslator>();
    if (!translator->load(QLocale(), QStringLiteral("qtbase"), QStringLiteral("_"),
                          QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        return false;
    }
    // Дальше им владеет application.
    translator->setParent(&application);
    QApplication::installTranslator(translator.release());
    return true;
}

} // namespace platform::ui
