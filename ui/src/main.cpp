#include "Desktop.hpp"
#include "FormModules.hpp"
#include "Translations.hpp"
#include <platform/client/CommandAddress.hpp>
#include <platform/client/UserFiles.hpp>
#include <platform/passport/ModuleLoader.hpp>

#include <QApplication>
#include <QMessageBox>
#include <QString>
#include <QStringList>
#include <QtGlobal>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

platform::ui::DesktopOptions readOptions(const QStringList& arguments) {
    std::vector<std::string> words;
    for (qsizetype i = 1; i < arguments.size(); ++i) {
        words.push_back(arguments[i].toStdString());
    }
    const std::string usage = "Запуск без аргументов открывает список подключений, иначе:\n"
                              "platform_desktop connect АДРЕС ПОРТ СЕРТИФИКАТ БАЗА [ЛОГИН]";
    if (words.empty()) {
        const std::filesystem::path connections = platform::client::userConnectionsFolder();
        if (connections.empty()) {
            throw std::invalid_argument(
                "Домашний каталог неизвестен, список подключений хранить негде. " + usage);
        }
        return {.drafts = platform::client::userDraftsFolder(), .connections = connections};
    }
    if ((words.size() != 5 && words.size() != 6) || words[0] != "connect") {
        throw std::invalid_argument(usage);
    }
    return {.address = platform::client::commandAddress(words),
            .infobase = words[4],
            .login = words.size() == 6 ? words[5] : std::string(),
            .drafts = platform::client::userDraftsFolder()};
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication application(argc, argv);
    if (!platform::ui::useRussian(application)) {
        qWarning("Нет перевода qtbase_ru: стандартные кнопки будут на английском");
    }
    try {
        platform::ui::Desktop desktop(
            readOptions(QApplication::arguments()),
            platform::ui::loadForms(platform::passport::defaultModulesFolder()),
            [](int code) { QCoreApplication::exit(code); });
        desktop.start();
        return QApplication::exec();
    } catch (const std::exception& error) {
        // Консоли у программы нет, поэтому окно.
        QMessageBox::critical(nullptr, QStringLiteral("Platform"), QString::fromUtf8(error.what()));
        return 1;
    }
}
